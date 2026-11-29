# gb_emu

The Game Boy and Game Boy Color emulator cores, behind one C API
(`include/gb_emu.h`). The game screen around it is `main/gb_*.cc`.

- `cores/peanut_gb/peanut_gb.h`: [Peanut-GB](https://github.com/deltabeard/Peanut-GB)
  v1.3.0 by Mahyar Koshkouei, MIT (notice at the top of the file and in
  `cores/peanut_gb/LICENSE`), unmodified. Runs Game Boy games (`gb_peanut.c`).
- `cores/walnut_cgb/walnut_cgb.h`: [Walnut-CGB](https://github.com/Mr-PauI/Walnut-CGB)
  v1.2.4 by Mr. Paul, MIT (`cores/walnut_cgb/LICENSE`), with the local changes
  listed in `cores/walnut_cgb/README.md` (from xteink-pokemon-game). Runs Game
  Boy Color games (`gb_walnut.c`, its names renamed).

Both copied from xteink-pokemon-game (`lib/PeanutGB`, `lib/WalnutCGB`); the
glue started from its `src/peanut_gb_impl.c` and `src/walnut_cgb_impl.c` (MIT).

Each core sends a finished line as brightness (0 black .. 255 white); the
front end turns that into the panel's grays. No sound: the cores leave the
APU to an outside library (Peanut-GB's examples use minigb_apu), not included
yet (`ENABLE_SOUND 0`).

Host test (no device): `bash components/gb_emu/tests/test_gb_emu.sh` builds
the cores with gcc and runs a small Game Boy program assembled by the test.
