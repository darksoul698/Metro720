#!/bin/bash
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq build-essential bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev curl xz-utils patch python3 cmake ninja-build git ca-certificates > /tmp/apt.log 2>&1
echo "apt exit: $?"
tail -3 /tmp/apt.log
echo "--- package check"
for p in build-essential bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev curl xz-utils patch python3 cmake ninja-build git; do
  if dpkg -s "$p" >/dev/null 2>&1; then echo "ok       $p"; else echo "MISSING  $p"; fi
done
cmake --version | head -1
python3 --version
git --version
