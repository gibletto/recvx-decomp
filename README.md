# Resident Evil - Code: Veronica X for MiSTer

Native MiSTer port of the PS2 version (US, SLUS-20184), based on [recvx-decomp](https://github.com/AshfordFamily/recvx-decomp).
Requires the [Pinedra GPU](https://github.com/catallo/pinedra-gpu) core.

No game data included. Bring a US disc image (`.iso`, `.bin` or `.chd`).

**Huge thanks to [fmil95](https://github.com/fmil95) and everyone who worked on recvx-decomp. None of this happens without them.**

> [!IMPORTANT]
> **Report MiSTer issues [here](https://github.com/gibletto/recvx-decomp/issues), not to recvx-decomp.**

Claude was used to write this.

## Features

- 60 fps via interpolation (30 Hz tick rate), or 30 fps
- OSD options for frame rate, texture filtering and dithering
- Memory card saves

## Install

Install through [Pinedra Collection](https://github.com/pinedra-collection/collection).

| Path | Contents |
|---|---|
| `/media/fat/pinedra/cvx/` | Program |
| `/media/fat/games/pinedra/cvx/` | Disc image and saves |

### CHD

A CHD is smaller (1.6 GB instead of 1.9) and unpacked while the game runs. Make it from your own `.iso` with chdman, which comes with MAME:

```
chdman createdvd -i cvx.iso -o cvx.chd -c zstd
```

Without `-c zstd` it is 4 % smaller and takes longer to unpack. CHDs made with `createcd` work too. A CHD that needs a parent doesn't.
With several images in the folder, `.iso` and `.bin` go first.

## Build

Requires Docker.

```
git submodule update --init include/recvx-decomp-cri include/recvx-decomp-katana
sh port/tools/mister/build.sh 0.4.6 dist
sh port/tests/pacing.sh
```

`port/tests/disc.c` compares two images of the same disc, for example an `.iso` with a CHD made from it.

MiSTer code is in `port/`. Changes to decompiled files are in `port/patch/` and applied at build time. Changes per release:
[CHANGELOG.md](port/CHANGELOG.md).

### vis.bin

`vis.bin` lists the parts of each room that a camera never sees, or only sees the front of, so that the port can skip them. It was
recorded on a PC: a build of this port ran all 205 rooms without a window, moved each camera over its whole area and let a bot play,
and a software depth buffer counted the visible pixels of every part. The file has hashes, camera bounds and flags, no game data.

The tools are in `port/tools/vis/`. You need a 32-bit PC build and your own disc image:

```
cmake -G Ninja -S port -B port/build-record -DCMAKE_BUILD_TYPE=Release -DCVX_RECORD=ON && ninja -C port/build-record
sh port/tools/vis/record.sh port/build-record/cvx disc.iso recordings TOUR 1 9000
sh port/tools/vis/record.sh port/build-record/cvx disc.iso recordings BOT 1 4000
python3 port/tools/vis/make.py recordings vis.bin TOUR1 BOT1
```

The released file is from 14 of these recordings: `TOUR` 1 to 3 (9000 frames) and 4 (6000), and `BOT` 1 to 4, 11 and 12 (4000) and 13 to
16 (3500), 11 to 16 with `CVX_60=2`.

---

# recvx-decomp

<img src="https://i.imgur.com/FreVpxO.png"/> 

## About

> [!IMPORTANT]
**AI policy**: LLMs produced negligible decompilation results in 2024 and also a good deal of 2025. Since we're trying our best not to mess up a 2-year-old project, we ask that any AI-generated submission is disclosed to us and handled responsibly. 

**recvx-decomp** is a reverse-engineering project for Resident Evil: Code Veronica X which has the goal of reconstructing the source code of the game by decompiling the MIPS in the PS2 ELF back to C. The project currently only works with the US release (**SLUS-20184**), with plans to add support for more regions in the future.

Currently, the engine and gameplay systems are decompiled, as well as the GFX code and the **CRI ADXT (Jan 26th, 2001)** lib employed by the game. Enemy AI is ~~still incomplete~~ (EDIT: done now, the game is decompiled). Testing is done by repackaging the retail disc with our own compiled ELF using a script, and trying out the results on PCSX2. 

Groundwork has been made for decompiling the Dreamcast and GameCube releases of Code Veronica; see the Resources section on this page for some links. Once the project is completed, there will be many potential uses of the code, including and beyond porting.

## Building

> [!IMPORTANT] 
You will have to provide your own files for the PS2 API, the project only works with the **2.0.0** and **3.0.3** versions of the SDK. **compile_config.json** outlines the paths where the build system expects the SCE stuff.

First clone the repository: 
```
git clone --recursive https://github.com/AshfordFamily/recvx-decomp.git
```

Next, place your copy of the `SLUS_201.84` file from inside the game disc into the `config` folder. 

For this part of the setup, you can use a dev container (or not):

### Dev Container route

If you're using an IDE that supports dev containers such as Visual Studio Code, you can simply open up the repo as a container (you'll need to have Docker or Podman installed on your machine to use this feature).

### Manual route

Install splat with the following command: 
```
pip install -r config/requirements.txt
```

---

**Follow these instructions after performing the step of one of the two routes above:**

Use this command to setup objdiff:
```
python compile.py --setup
```

Once done, you should see a newly-generated `objdiff.json` project file and a `config/asm` folder.

From now on, to build this project you just need to run the compile script each time:
```
python compile.py
```

Note: if you're using Linux, wibo is needed in order to run `mwccps2.exe`. A small prompt with install steps for it will appear if the script can't find wibo in your path.

You can repackage CVX's disc image with the compiled ELF to see the decompiled code in action. You need to put your ISO dump of the game's DVD on the `iso` folder, and extract its contents there:
```
python mkiso.py -m extract --iso iso/RE_CVX.iso
```

Then repackage the ISO:
```
python mkiso.py -m insert
```

If the process is successful, there should be a new file called `RECVX_NEW.iso` that you'll be able to use to test the project with a PS2 emulator or a modded console.  

## Resources

Related decomp projects:
- [Resident Evil - Code: Veronica X (Nintendo GameCube)](https://github.com/fmil95/recvx-gc-decomp)
- [Resident Evil - Code: Veronica (Dreamcast)](https://github.com/fmil95/recv-dc-decomp)
- [Dino Stalker](https://github.com/fmil95/dinostalkRE)
- [Fahrenheit](https://github.com/fmil95/santamonica)
- [Fatal Frame](https://github.com/Mikompilation/Himuro)
- [Legacy of Kain: Soul Reaver](https://github.com/fmil95/soul-re)
- [Legacy of Kain: Soul Reaver 2](https://github.com/fmil95/soul-re2)

Also be sure to check out these [neat patches for PCSX2](https://github.com/fmil95/cvxpacchi). AshfordFamily's org avatar fan art was designed by [fishiiarts_](https://www.instagram.com/fishiiarts_/).

## Disclaimer

recvx-decomp is licensed under **MIT License**, which allows for commercial use of the project's code. However, for commercializing ports of the game to modern platforms we still very much recommend contacting Capcom first for a proper publishing deal. 
