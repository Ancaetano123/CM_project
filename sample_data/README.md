# SIMULATED sample logs

**These are not measurements.** They were produced by `sim/sim.cpp`, which runs the real test logic
of the firmware with an invented radio channel (distance-based path loss, random fading, a fixed
noise floor, a simple rule for collisions). They exist for one purpose: to try out analysis code
before real logs exist. Every row carries a `site` label starting with `SIMULATED`, every `BOOT` line
says `SIMULATED=1`, and all dates are 1 January 2000.

Never show these numbers as results. In particular, the collision folder only reflects the rule
built into the simulator (6 dB needed against the same spreading factor), not how LoRa behaves.

| Folder | Scene | Commands |
|---|---|---|
| `sweep_node1_transmitter`, `sweep_node2_receiver` | two boards 1300 m apart on a weak link | `run sf=7-12 bw=125,250 n=40 to=2`, `ping sf=7,9,11 n=20 to=2`, `run sf=10 cr=5-8 n=40 to=2 pwr=14,8` |
| `adr_node1_gateway`, `adr_node3_node` | the node walks from 5 m to 2100 m and back | `adr to=3 time=640 rev=1` |
| `collision_node1_transmitter`, `collision_node2_receiver`, `collision_node4_interferer` | receiver in the middle, 300 m from each transmitter | see below |

Collision runs: 4609 `shadow pwr=8 every=2` with `run sf=7,9 pwr=14,8 n=40 to=2`;
4610 `shadow sf=7 pwr=14 every=2` with `run sf=9,10 n=40 to=2`;
4611 the timing check, `shadow pwr=14 every=2 off=900` with `run sf=9 n=30 to=2`.

How they were made (WSL or Linux, from the `sim` folder, after `g++ -O1 -std=c++17 -pthread -o sim_bench sim.cpp`):

```
./sim_bench --node 1,heltec,0 --node 2,heltec,1300 --exp 3.5 --seed 7 --until 3700 --out sweep \
  --cmd 1,3,"run sf=7-12 bw=125,250 n=40 to=2" --cmd 1,1720,"ping sf=7,9,11 n=20 to=2" \
  --cmd 1,2080,"run sf=10 cr=5-8 n=40 to=2 pwr=14,8"
./sim_bench --node 1,heltec,0 --node 3,nesso,5 --move 3,40,5 --move 3,280,2100 --move 3,340,2100 --move 3,580,5 \
  --exp 3.5 --seed 11 --cmd 1,2,"adr to=3 time=640 rev=1" --until 700 --out adr
./sim_bench --node 1,heltec,0 --node 2,heltec,300 --node 4,heltec,600 --exp 3.0 --seed 5 --until 900 --out collision \
  --cmd 4,1,"shadow pwr=8 every=2" --cmd 1,3,"run sf=7,9 pwr=14,8 n=40 to=2" \
  --cmd 4,400,"shadow sf=7 pwr=14 every=2" --cmd 1,402,"run sf=9,10 n=40 to=2" \
  --cmd 4,700,"shadow pwr=14 every=2 off=900" --cmd 1,702,"run sf=9 n=30 to=2"
```

Each `node<id>.log` was then turned into a folder of CSV files with
`python tools/station.py --replay node<id>.log --web-port 0 --speed 0 --site SIMULATED_<scene>`.
