# Third-party notices

This repository's code is GPL-3.0-or-later ([LICENSE](LICENSE)) and contains no code of others. The DSP side declares by hand the
parts of the Hexagon DSP's system interface that it calls: names, argument lists, constants and structure layouts, as the public
sources below give them. A few of those declarations are necessarily the same as the sources' own lines (a field, a prototype, a
typedef). The sources, their holders and their licences, with the full texts in [LICENSES](LICENSES):

| Here | What is declared | Source | Holder and licence |
|---|---|---|---|
| `dsp/sys/AEEStdErr.h` | three error codes | [qualcomm/fastrpc](https://github.com/qualcomm/fastrpc) `inc/AEEStdErr.h` | Qualcomm Innovation Center, Inc., BSD-3-Clause ([text](LICENSES/fastrpc-BSD-3-Clause.txt)) |
| `dsp/sys/HAP_farf.h` | `HAP_debug_v2` | fastrpc `inc/HAP_debug.h` | the same |
| `dsp/thorflow_skel.c` | a FastRPC interface's argument array, scalars word, and open and close methods | fastrpc `inc/remote.h`, `src/mod_table.c` | the same |
| `dsp/sys/HAP_mem.h` | `HAP_mmap_get`, `HAP_mmap_put` | [qualcomm/QcNode](https://github.com/qualcomm/QcNode) `tests/unit_test/Library/FadasIfaceCore/Mock/HAP_mem.h` | Qualcomm Technologies, Inc., BSD-3-Clause-Clear ([text](LICENSES/QcNode-BSD-3-Clause-Clear.txt)) |
| `dsp/sys/qurt.h` | threads and their attributes, HVX locking | [halide/Halide](https://github.com/halide/Halide) `src/runtime/mini_qurt.h` | MIT CSAIL, Google and other contributors, MIT ([text](LICENSES/Halide-MIT.txt)) |
| `dsp/sys/qurt.h` | semaphores, cache maintenance, clocks, HVX units, a thread's priority and id | [qualcomm/hexagon-hypervisor](https://github.com/qualcomm/hexagon-hypervisor) `libs/qurt/include` | Qualcomm Technologies, Inc., BSD-3-Clause-Clear ([text](LICENSES/hexagon-hypervisor-BSD-3-Clause-Clear.txt)) |
| `dsp/sys/qurt.h` | the priority's argument, newer thread-attribute fields | [LibreStatic/lightforge-hvx](https://github.com/LibreStatic/lightforge-hvx) `dsp/dsp_common.h` | FacuM, MIT ([text](LICENSES/lightforge-hvx-MIT.txt)) |
| `dsp/sys/HAP_power.h`, `HAP_dcvs.h` | the clock request (type 7) and its steps | [tinygrad/tinygrad](https://github.com/tinygrad/tinygrad) `tinygrad/runtime/ops_dsp.py`; lightforge-hvx `dsp/lfrife_skel.c`, `docs/rife.md` | the tiny corp, MIT ([text](LICENSES/tinygrad-MIT.txt)); FacuM, MIT |
| `dsp/sys/HAP_power.h` | the order of a vote and its release | [qualcomm/QHLHub](https://github.com/qualcomm/QHLHub) `qhl/tests/inc/vector/qhl_common.h` | Qualcomm Technologies, Inc., BSD-3-Clause-Clear ([text](LICENSES/QHLHub-BSD-3-Clause-Clear.txt)) |
| `dsp/sys/HAP_compute_res.h` | the VTCM resource calls (names and arguments) | lightforge-hvx `dsp/lfhvx_skel.c` | FacuM, MIT |
| `build_dsp.sh` | the loader's segment layout | lightforge-hvx `docs/cdsp-spike.md` | FacuM, MIT |
| `dsp/kernels/bacteria_weights_run4_v2.h`, `dsp/kernels/bacteria_hvx_v2.h` | BacterIA (run4) recurrent micro-CNN HUD-hold architecture and quantized weights | ZeroFG BacterIA experimental export (`hy300leosquizz-ctrl`) | hy300leosquizz-ctrl (ZeroFG), MIT ([text](LICENSES/BacterIA-MIT.txt)) |

The sources were compared line by line at these commits: fastrpc cee3789f, QcNode c872b28c, Halide 7c764e87, hexagon-hypervisor
ce77e35d, lightforge-hvx 18022c06, tinygrad 0f4696fd, QHLHub c918d6f8.

**Facts, not code.** What `host/` reads from the user's `Lossless.dll` (the frame-generation shaders as SPIR-V in its RCDATA
resources, and the performance set's modules 255, 256 and 280 to 302 taken from their FP16 twins at resource id + 49) is the layout
that lsfg-vk and the projects built on it read. None of their code is in this repository.
