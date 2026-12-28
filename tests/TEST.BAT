# Run by SHELL.PRG in the B2 test (kernel/b2test.c); tests/run.sh checks the output.
ver
echo hello from TEST.BAT
mkdir C:\SHT
cd C:\SHT
copy C:\HELLO.TXT COPY.TXT
type COPY.TXT
dir
del COPY.TXT
cd \
rmdir C:\SHT
HELLO one two three
echo status $?
SPAWN
echo spawn status $?
SIGTEST
echo sigtest status $?
UFSTEST
echo ufstest status $?
MEMTEST
echo memtest status $?
LIBCTEST one two
echo libctest status $?
NOSUCH
exit 7
