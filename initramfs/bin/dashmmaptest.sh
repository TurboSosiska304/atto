#!/bin/sh
# Regression: repeated command substitution with external applets must not lose
# mmap-backed heap pages in dash/musl (atto 0.5 defect).
i=0
while [ $i -lt 30 ]; do
  a=$(/bin/toybox echo "hello world number $i")
  b=$(/bin/toybox printf '%s-%s' "$i" "payload")
  c=$(/bin/toybox true && /bin/toybox echo ok$i)
  if [ "$a" != "hello world number $i" ]; then
    echo "dash-mmap: bad a at $i: $a"
    exit 1
  fi
  if [ "$b" != "$i-payload" ]; then
    echo "dash-mmap: bad b at $i: $b"
    exit 1
  fi
  if [ "$c" != "ok$i" ]; then
    echo "dash-mmap: bad c at $i: $c"
    exit 1
  fi
  eval "v$i=\$a"
  i=$((i+1))
done
# Traverse the variable table (listvars path) after churn.
set >/dev/null
eval "last=\$v29"
echo "dash-mmap last=$last"
echo "dash-mmap ok"
