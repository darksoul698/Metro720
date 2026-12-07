S=/tmp/metrodash-work
mkdir -p $S/dash/zlib
cp /root/ziptest/src/zlib/* $S/dash/zlib/ && cp /root/xsdk-gcc-work/src/binutils-2.47/zlib/LICENSE $S/dash/zlib/ || exit 1
rm -f /root/dash/build/dash.xex
bash $S/wsl/build_dash.sh > /tmp/dash_build.log 2>&1
echo exit $?
grep -m10 -A8 "error:\|FAILED" /tmp/dash_build.log
tail -5 /tmp/dash_build.log
[ -f /root/dash/build/dash.xex ] && cp /root/dash/build/dash.xex $S/dash.xex && echo copied
