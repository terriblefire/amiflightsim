#!/bin/sh
# Download the source data for the EGPK scenery into cache/, whatever is not there yet.
mkdir -p cache
get() { # file url
	[ -s "cache/$1" ] && return
	echo "fetching $1"
	curl -sfL --retry 3 -A scenery-converter/1.0 -o "cache/$1.part" "$2" && mv "cache/$1.part" "cache/$1" && return
	echo "could not fetch $2" >&2
	return 1
}
dem=https://copernicus-dem-30m.s3.amazonaws.com
cover=https://esa-worldcover.s3.eu-central-1.amazonaws.com/v200/2021/map
fg=https://gitlab.com/flightgear/fgdata/-/raw/next
oa=https://davidmegginson.github.io/ourairports-data
bad=0
# the first three are the scenery; all are for the heights of the approaches
for t in N55_00_W004 N55_00_W005 N55_00_W006 N55_00_W003 N56_00_W003 N56_00_W004 N56_00_W005; do
	n=Copernicus_DSM_COG_10_${t}_00_DEM
	get $n.tif $dem/$n/$n.tif || bad=1
done
n=ESA_WorldCover_10m_2021_v200_N54W006_Map.tif
get $n $cover/$n || bad=1
get apt.dat.gz $fg/Airports/apt.dat.gz || bad=1
# the UK's own data comes out every four weeks: when this one is gone, the pages "Digital datasets"
# and "Dataset evaluation" of the site have the date of the next. NATS does not allow it to be passed on as it is.
airac=20261224
nats=https://nats-uk.ead-it.com/cms-nats/export/sites/default/en/Publications/digital-datasets
get aip-$airac.zip $nats/ICAO_AIP/EG_AIP_DS_${airac}_XML.zip || bad=1
# the preferred routes: AIRAC-13-2026 is the 13th edition of the year
get srd-$airac.zip $nats/SRD/AIRAC-13-2026.zip || bad=1
get ifp-$airac.zip $nats/IFP/EG_IFP_DS_${airac}_XML.zip || bad=1
# this one has no fixed interval: the same page has its date
vrp=20260903
get vrp-$vrp.zip $nats/VRP/EG_VRP_DS_AREA1_FULL_${vrp}_CSV.zip || bad=1
# for tools/routes.py
get runways.csv $oa/runways.csv || bad=1
# the buildings of the airfields, from OpenStreetMap by way of the Overpass API
get EGPF.osm.json "https://overpass-api.de/api/interpreter?data=%5Bout%3Ajson%5D%5Btimeout%3A60%5D%5Bbbox%3A55.855%2C-4.465%2C55.888%2C-4.400%5D%3B%28way%5Bbuilding%5D%3Bnode%5Baeroway%5D%3B%29%3Bout%20tags%20geom%3B" || bad=1
get EGPK.osm.json "https://overpass-api.de/api/interpreter?data=%5Bout%3Ajson%5D%5Btimeout%3A60%5D%5Bbbox%3A55.480%2C-4.630%2C55.525%2C-4.555%5D%3B%28way%5Bbuilding%5D%3Bnode%5Baeroway%5D%3B%29%3Bout%20tags%20geom%3B" || bad=1
exit $bad
