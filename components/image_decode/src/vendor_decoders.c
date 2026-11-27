/* Compiles the vendored decoders with decoder_config.h in effect:
 * miniz (inflate only, for pngle), pngle (PNG) and TJpgDec (JPEG, 8-bit
 * grayscale output, see third_party/tjpgd/tjpgdcnf.h). */
#include "decoder_config.h"

#include "../third_party/miniz/miniz.c"
#include "../third_party/pngle/pngle.c"
#include "../third_party/tjpgd/tjpgd.c"
