#define MINIH264_IMPLEMENTATION
#include "minih264e.h"
int smoke(void){ return (int)sizeof(H264E_persist_t) + (int)sizeof(H264E_scratch_t); }
