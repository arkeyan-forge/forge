// Built without FFmpeg (ARKEYAN_FFMPEG=OFF): XMA contexts produce no audio.
#include "xma_decoder.h"

std::unique_ptr<XmaFrameDecoder> CreateXmaFrameDecoder() { return nullptr; }
