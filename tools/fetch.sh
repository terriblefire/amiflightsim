#!/bin/sh
# Download the source data for the scenery into cache/, whatever is not there yet; with "flite", only the program of the voice.
# Two of these may run at once: what is not finished has the number of the process in its name.
mkdir -p cache
get() { # file url
	[ -s "cache/$1" ] && return
	echo "fetching $1"
	curl -sfL --retry 3 -A scenery-converter/1.0 -o "cache/$1.part$$" "$2" && mv "cache/$1.part$$" "cache/$1" && return
	rm -f "cache/$1.part$$"
	echo "could not fetch $2" >&2
	return 1
}
if [ "$1" = flite ]; then              # always the same one
	get flite-6c9f20dc.tar.gz https://github.com/festvox/flite/archive/6c9f20dc915b17f5619340069889db0aa007fcdc.tar.gz
	exit
fi
dem=https://copernicus-dem-30m.s3.amazonaws.com
cover=https://esa-worldcover.s3.eu-central-1.amazonaws.com/v200/2021/map
fg=https://gitlab.com/flightgear/fgdata/-/raw/next
oa=https://davidmegginson.github.io/ourairports-data
bad=0
# The land of the UK, and of its neighbours where it can be seen from there. For each degree of latitude,
# the degrees of longitude from and to, west below 0. The Channel Islands are not in it.
land="60:-3:-1 59:-4:-2 58:-8:-3 57:-9:-2 56:-8:-3 55:-9:-2 54:-9:-1 53:-7:0 52:-6:1 51:-6:1 50:-6:1 49:-7:-6"
name() { # latitude longitude, as in N55 W005
	if [ "$2" -lt 0 ]; then printf 'N%02d %s%03d' "$1" W $((-$2)); else printf 'N%02d %s%03d' "$1" E "$2"; fi
}
for row in $land; do
	la=${row%%:*} rest=${row#*:}
	lo=${rest%:*}
	while [ "$lo" -le "${rest#*:}" ]; do
		set -- $(name "$la" "$lo")
		n=Copernicus_DSM_COG_10_${1}_00_${2}_00_DEM
		echo "$n.tif $dem/$n/$n.tif"
		set -- $(name $((la / 3 * 3)) $(((lo + 180) / 3 * 3 - 180)))    # these are 3 degrees across
		n=ESA_WorldCover_10m_2021_v200_$1$2_Map.tif
		echo "$n $cover/$n"
		lo=$((lo + 1))
	done
done | sort -u >cache/land.list$$
running=0
while read -r file url; do              # four at a time
	get "$file" "$url" || touch cache/land.bad$$ &
	running=$((running + 1))
	[ $((running % 4)) = 0 ] && wait
done <cache/land.list$$
wait
[ -e cache/land.bad$$ ] && bad=1
rm -f cache/land.bad$$ cache/land.list$$
get apt.dat.gz $fg/Airports/apt.dat.gz || bad=1
# the UK's own data comes out every four weeks: when this one is gone, the pages "Digital datasets"
# and "Dataset evaluation" of the site have the date of the next. NATS does not allow it to be passed on as it is.
airac=20261224
nats=https://nats-uk.ead-it.com/cms-nats/export/sites/default/en/Publications/digital-datasets
get aip-$airac.zip $nats/ICAO_AIP/EG_AIP_DS_${airac}_XML.zip || bad=1
# the preferred routes: AIRAC-13-2026 is the 13th edition of the year
get srd-$airac.zip $nats/SRD/AIRAC-13-2026.zip || bad=1
# the squawk codes of each unit
get ssr-$airac.zip $nats/SSRList/EG_SSR_CODE_DS_2026_12_24_XLSX.zip || bad=1
get ifp-$airac.zip $nats/IFP/EG_IFP_DS_${airac}_XML.zip || bad=1
# this one has no fixed interval: the same page has its date
vrp=20260903
get vrp-$vrp.zip $nats/VRP/EG_VRP_DS_AREA1_FULL_${vrp}_CSV.zip || bad=1
# which airports are in the country and which have closed; and where runways begin
get airports.csv $oa/airports.csv || bad=1
get runways.csv $oa/runways.csv || bad=1
# the buildings of the airfields, from OpenStreetMap by way of the Overpass API
get EGPF.osm.json "https://overpass-api.de/api/interpreter?data=%5Bout%3Ajson%5D%5Btimeout%3A60%5D%5Bbbox%3A55.855%2C-4.465%2C55.888%2C-4.400%5D%3B%28way%5Bbuilding%5D%3Bnode%5Baeroway%5D%3B%29%3Bout%20tags%20geom%3B" || bad=1
get EGPK.osm.json "https://overpass-api.de/api/interpreter?data=%5Bout%3Ajson%5D%5Btimeout%3A60%5D%5Bbbox%3A55.480%2C-4.630%2C55.525%2C-4.555%5D%3B%28way%5Bbuilding%5D%3Bnode%5Baeroway%5D%3B%29%3Bout%20tags%20geom%3B" || bad=1
# what stands on all airfields of the UK, and where aircraft wait there
get uk.osm.json "https://overpass-api.de/api/interpreter?data=%5Bout%3Ajson%5D%5Btimeout%3A170%5D%5Bbbox%3A49.8%2C-8.7%2C60.9%2C1.9%5D%3B%28node%5Baeroway~%22%5E%28holding_position%7Ctower%29%24%22%5D%3Bway%5Bbuilding%5D%5Baeroway%5D%3B%29%3Bout%20tags%20geom%3B" || bad=1
exit $bad
