# dash smoke script for atto
/bin/dash -c 'echo dash ok'

x=world
echo "hello $x"

echo hi | { read v; echo "pipe $v"; }

echo redir > /dash_redir_out
read r < /dash_redir_out
echo "redir $r"

for i in 1 2 3; do
  echo "n$i"
done

if [ "$x" = "world" ]; then
  echo ifok
else
  echo ifbad
fi

case $x in
  world) echo caseok ;;
  *) echo casebad ;;
esac

echo dash script done
