# PC simulation of the test bench

`sim.cpp` compiles the firmware's test logic (`firmware/src/bench.h`, unchanged) together with an
invented radio channel. Each simulated board is a process; a scheduler moves time forward and
decides which packets arrive. It was written to test the logic before flashing, and it lets you
try commands without hardware.

Its output is not a measurement and must never be presented as one. The channel is a guess:
path loss 31.2 dB at 1 m plus 10 x exponent x log10(distance), random fading per packet, noise floor
from bandwidth and a 6 dB noise figure, a steep success curve at the SX1262 demodulation limit, and
a simple collision rule. Radio delays are far shorter than on real hardware.

Build and run (WSL or Linux):

```
g++ -O1 -std=c++17 -pthread -o sim_bench sim.cpp
./sim_bench --node 1,heltec,0 --node 2,nesso,400 --exp 3.2 --cmd 1,2,"hello" --cmd 1,15,"run sf=7-9 n=20 to=2" --until 150 --out out
cat out/node2.log
```

Options: `--node id,type,x[,clock_error_ppm]` (x in metres), `--move id,t,x` (waypoints), `--loss a,b,dB`
(a wall between two boards), `--cmd id,t,"text"` (type a command at time t), `--exp`, `--sigma`, `--nf`,
`--until`, `--seed`, `--out`, `--trace`. Running it with no option prints the list.

The log files have the format of the logger's `raw.log`, so `python tools/station.py --replay out/node2.log`
shows them on the live page (with a "replay" banner).
