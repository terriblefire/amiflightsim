#!/usr/bin/env python3
"""Put the part of CMU Flite that AmiFS speaks with into build/flite, from cache/ (tools/fetch.sh gets it), with our changes.
Its licence is in build/flite/COPYING. Written there: sources.mk, the list for make."""
import re
import shutil
import sys
import tarfile
from pathlib import Path

TAR, OUT = Path(sys.argv[1]), Path(sys.argv[2])
# what is linked when it speaks with cmu_us_kal: nothing for other languages, other kinds of voices or files
SOURCES = """
src/audio: au_streaming
src/hrg: cst_ffeature cst_item cst_relation cst_utterance
src/lexicon: cst_lexicon cst_lts
src/regex: cst_regex regexp
src/speech: cst_lpcres cst_track cst_wave cst_wave_utils g721 g72x
src/stats: cst_cart
src/synth: cst_ffeatures cst_phoneset cst_synth cst_utt_utils cst_voice
src/utils: cst_endian cst_error cst_features cst_file_stdio cst_string cst_tokenstream cst_url cst_val cst_val_const cst_val_user
src/wavesynth: cst_diphone cst_sigpr cst_sts cst_units
lang/cmulex: cmu_lex cmu_lex_data cmu_lex_entries cmu_lts_model cmu_lts_rules cmu_postlex
lang/cmu_us_kal: cmu_us_kal cmu_us_kal_diphone cmu_us_kal_lpc cmu_us_kal_res cmu_us_kal_residx cmu_us_kal_ressize
lang/usenglish: us_aswd us_dur_stats us_durz_cart us_expand us_f0_model us_f0lr us_ffeatures us_gpos us_int_accent_cart us_int_tone_cart
lang/usenglish: us_nums_cart us_phoneset us_phrasing_cart us_pos_cart us_text usenglish
"""
CHANGED = "    /* changed for AmiFS */\n"


def change(name, *pairs):
    path = OUT / name
    text = path.read_text(encoding="latin-1")
    for old, new in pairs:
        if text.count(old) != 1:
            sys.exit(f"flite.py: {name} is not what it was: {old[:60]!r} is there {text.count(old)} times")
        text = text.replace(old, new)
    path.write_text(text, encoding="latin-1")


shutil.rmtree(OUT, ignore_errors=True)
OUT.mkdir(parents=True)
files = [f"{where}/{name}.c" for where, names in (l.split(": ") for l in SOURCES.split("\n") if l) for name in names.split()]
with tarfile.open(TAR) as tar:
    for member in tar:
        name = member.name.partition("/")[2]
        if member.isfile() and (name in files or name in ("COPYING", "ACKNOWLEDGEMENTS") or name.endswith(".h") and name.startswith(("include/", "src/", "lang/usenglish", "lang/cmulex", "lang/cmu_us_kal/"))):
            path = OUT / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(tar.extractfile(member).read())
# tables that are included by those
included = {str(Path(f).parent / name) for f in files if (OUT / f).exists()
            for name in re.findall(r'^\s*#include "([^"]+\.c)"', (OUT / f).read_text(encoding="latin-1"), re.M)}
with tarfile.open(TAR) as tar:
    for member in tar:
        name = member.name.partition("/")[2]
        if name in included:
            (OUT / name).write_bytes(tar.extractfile(member).read())
missing = [f for f in [*files, *sorted(included)] if not (OUT / f).exists()]
if missing:
    sys.exit(f"flite.py: not in {TAR}: {missing}")

# names of features are compared all the time, and most differ in the first letter
change("include/cst_string.h", ("#define cst_streq(A,B) (strcmp(A,B) == 0)", """/* changed for AmiFS */
static __inline__ int cst_streq_fast(const char *a, const char *b)
{
    while (*a == *b)
    {
	if (*a == 0)
	    return 1;
	a++;
	b++;
    }
    return 0;
}
#define cst_streq(A,B) cst_streq_fast((const char *)(A),(const char *)(B))"""))
change("src/hrg/cst_ffeature.c", ('        if (strchr(":.",tokenstring[i]))', CHANGED + "        if (tokenstring[i] == ':' || tokenstring[i] == '.')"))
# an example that plays the sound, which we do ourselves
streaming = (OUT / "src/audio/au_streaming.c").read_text(encoding="latin-1")
change("src/audio/au_streaming.c", (streaming[streaming.index("int audio_stream_chunk("):], "/* changed for AmiFS: audio_stream_chunk() was here */\n"))
# the past in a straight line rather than in a ring, so that the loop for each sample has no tests in it
sigpr = (OUT / "src/wavesynth/cst_sigpr.c").read_text(encoding="latin-1")
start = sigpr.index("cst_wave *lpc_resynth_fixedpoint")
body = sigpr[start:sigpr.index("cst_wave *lpc_resynth_sfp")]
loop = body[body.index("	/* resynthesis the signal */"):body.index("        if (lpcres->asi && (r-stream_mark")]
new = body.replace(loop, CHANGED + """	{
	    const int n = lpcres->num_channels;
	    int *out = past + n;

	    for (j=0; j < pm_size_samps; j++,r++,out++)
	    {
		const int *back = out, *c = lpccoefs;
		int sum = ulaw_to_short_table[lpcres->residual[r]] * 16384;

		for (ci=n; ci > 0; ci--)
		    sum += *c++ * *--back;
		*out = sum / 16384;
		w->samples[r] = (short)*out;
	    }
	    for (k=0; k < n; k++)
		past[k] = past[pm_size_samps+k];
	}
""")
for old, to in (("    int *outbuf, *lpccoefs;", "    int *past, *lpccoefs, most = 0;"), ("cst_free(outbuf)", "cst_free(past)"),
                ("    outbuf = cst_alloc(int,1+lpcres->num_channels);", """    for (i=0; i<lpcres->num_frames; i++)
	if (lpcres->sizes[i] > most) most = lpcres->sizes[i];
    past = cst_alloc(int,most+lpcres->num_channels);"""), ("i,j,r,o,k", "i,j,r,k"), ("    int ci,cr;", "    int ci;"),
                ("    for (r=0,o=lpcres->num_channels,i=0;", "    for (r=0,i=0;")):
    if new.count(old) != 1:
        sys.exit(f"flite.py: cst_sigpr.c is not what it was: {old!r}")
    new = new.replace(old, to)
change("src/wavesynth/cst_sigpr.c", (body, new))
# the voice unpacked: src/voice/unpack.c makes these two tables from the packed ones, which are kept aside for it
(OUT / "packed").mkdir()
for name in ("diphone", "res", "residx"):
    shutil.copyfile(OUT / f"lang/cmu_us_kal/cmu_us_kal_{name}.c", OUT / f"packed/cmu_us_kal_{name}.c")
change("lang/cmu_us_kal/cmu_us_kal_diphone.c", ('  "g721"\n', '  "ulaw" /* changed for AmiFS */\n'))
(OUT / "sources.mk").write_text("FLITE := " + " ".join(files) + "\n")
