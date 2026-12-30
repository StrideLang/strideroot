/*
    Stride desktop runtime: the "rtaudio" driver.

    Runs the audio block domain in RtAudio's callback, once per block of
    _AudioBlockSize frames. The block domain's process runs the audio domain
    once per frame of the block (a loop the compiler makes, because the
    audio domain's rate is _AudioBlockSize times the block domain's); the
    audio domain's tickFunction, __stride_audio_next_frame, moves to the next
    frame at the start of each of its ticks.

    - AudioIn and AudioOut (in the audio domain) read and write the current
      frame: __stride_audio_in, __stride_audio_out.
    - AudioBlockRead and AudioBlockWrite (in the block domain) read and write
      any frame of the block: __stride_audio_block_read, _write.

    The device's buffer can be any size: frames go through a FIFO of one
    block, so the program hears its input one block later.

    Settings (DomainConfigure), applied when the domain starts:
      _AudioDeviceRate, _AudioBufferSize, _AudioDeviceIndex (-1: default),
      _AudioNumInputChannels, _AudioNumOutputChannels, _FlushDenormals.
    RtAudio owns the audio thread, so with _FlushDenormals on each callback
    treats subnormal numbers as zero and gives the thread its mode back.

    Copyright (C) 2022-2026 Andres Cabrera
    Licensed under the terms of the GNU Affero General Public License v3.
*/

#include "stride_host.h"

#include <RtAudio.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace {

struct Settings {
  double rate = 48000;
  double bufferSize = 256;
  double device = -1;
  double inChannels = 0;
  double outChannels = 2;
  double flushDenormals = 0; // 1: subnormal numbers are zero in callbacks
};

struct AudioBlocks {
  const StrideDomainInfo *domain = nullptr;
  void *state = nullptr;
  unsigned blockSize = 1; // frames per tick of the domain
  Settings settings;      // applied on the next start
  Settings active;        // of the open stream
  std::unique_ptr<RtAudio> audio;

  // The block the domain works on: input frames, and the output it writes
  unsigned ins = 0;
  unsigned outs = 0;
  std::vector<float> inBlock;
  std::vector<float> outBlock;
  // The FIFO: the device's frames fill fifoIn, and take the previous
  // block's output from fifoOut
  std::vector<float> fifoIn;
  std::vector<float> fifoOut;
  unsigned position = 0;
  int frame = -1; // the audio domain's current frame in the block
};

// The block the running process works on (the audio thread's)
thread_local AudioBlocks *g_blocks = nullptr;

void runBlock(AudioBlocks *blocks) {
  std::copy(blocks->fifoIn.begin(), blocks->fifoIn.end(),
            blocks->inBlock.begin());
  std::fill(blocks->outBlock.begin(), blocks->outBlock.end(), 0.0f);
  blocks->frame = -1;
  g_blocks = blocks;
  blocks->domain->process(blocks->state);
  g_blocks = nullptr;
  std::copy(blocks->outBlock.begin(), blocks->outBlock.end(),
            blocks->fifoOut.begin());
}

int callback(void *outputBuffer, void *inputBuffer, unsigned int frames,
             double, RtAudioStreamStatus, void *userData) {
  auto *blocks = static_cast<AudioBlocks *>(userData);
  StrideFloatMode own = {0, 0};
  if (blocks->active.flushDenormals == 1.0) {
    own = stride_host_flush_denormals(1);
  }
  const float *in = static_cast<const float *>(inputBuffer);
  float *out = static_cast<float *>(outputBuffer);
  const unsigned ins = blocks->ins;
  const unsigned outs = blocks->outs;
  for (unsigned i = 0; i < frames; ++i) {
    const unsigned p = blocks->position;
    if (ins > 0 && in) {
      std::memcpy(&blocks->fifoIn[p * ins], in + i * ins, ins * sizeof(float));
    }
    if (out && outs > 0) {
      std::memcpy(out + i * outs, &blocks->fifoOut[p * outs],
                  outs * sizeof(float));
    }
    if (++blocks->position == blocks->blockSize) {
      blocks->position = 0;
      runBlock(blocks);
    }
  }
  stride_host_restore_float_mode(own);
  return 0;
}

int create(const StrideDomainInfo *domain, void *state, void **instance) {
  auto *blocks = new AudioBlocks;
  blocks->domain = domain;
  blocks->state = state;
  // The sample rate is the rate variable's (the audio domain's rate); the
  // domain's own rate is the block rate
  if (domain->rate_variable && *domain->rate_variable > 0) {
    blocks->settings.rate = *domain->rate_variable;
  } else if (domain->default_rate > 0) {
    blocks->settings.rate = domain->default_rate;
  }
  if (domain->rate_variable && domain->default_rate > 0) {
    blocks->blockSize = static_cast<unsigned>(
        std::lround(blocks->settings.rate / domain->default_rate));
    blocks->blockSize = std::max(1u, blocks->blockSize);
  }
  *instance = blocks;
  return STRIDE_HOST_OK;
}

int start(void *instance) {
  auto *blocks = static_cast<AudioBlocks *>(instance);
  if (blocks->audio && blocks->audio->isStreamRunning()) {
    return STRIDE_HOST_OK;
  }
  if (blocks->audio && blocks->audio->isStreamOpen()) {
    blocks->audio->closeStream();
  }
  blocks->audio = std::make_unique<RtAudio>();
  blocks->audio->showWarnings(false);
  if (blocks->audio->getDeviceCount() == 0) {
    std::fprintf(stderr, "stride: no audio devices\n");
    return STRIDE_HOST_ERROR;
  }
  const Settings &s = blocks->settings;
  RtAudio::StreamParameters outParams;
  RtAudio::StreamParameters inParams;
  outParams.deviceId = s.device >= 0 ? static_cast<unsigned>(s.device)
                                     : blocks->audio->getDefaultOutputDevice();
  outParams.nChannels = static_cast<unsigned>(s.outChannels);
  inParams.deviceId = s.device >= 0 ? static_cast<unsigned>(s.device)
                                    : blocks->audio->getDefaultInputDevice();
  inParams.nChannels = static_cast<unsigned>(s.inChannels);

  // The block and the FIFO, for the channels this stream opens
  blocks->ins = static_cast<unsigned>(s.inChannels);
  blocks->outs = static_cast<unsigned>(s.outChannels);
  blocks->inBlock.assign(blocks->blockSize * blocks->ins, 0.0f);
  blocks->outBlock.assign(blocks->blockSize * blocks->outs, 0.0f);
  blocks->fifoIn.assign(blocks->blockSize * blocks->ins, 0.0f);
  blocks->fifoOut.assign(blocks->blockSize * blocks->outs, 0.0f);
  blocks->position = 0;

  unsigned int frames = static_cast<unsigned>(s.bufferSize);
  blocks->active = s;
  RtAudioErrorType err = blocks->audio->openStream(
      s.outChannels > 0 ? &outParams : nullptr,
      s.inChannels > 0 ? &inParams : nullptr, RTAUDIO_FLOAT32,
      static_cast<unsigned>(s.rate), &frames, &callback, blocks);
  if (err != RTAUDIO_NO_ERROR) {
    std::fprintf(stderr, "stride: audio: %s\n",
                 blocks->audio->getErrorText().c_str());
    return STRIDE_HOST_ERROR;
  }
  blocks->active.bufferSize = frames;
  blocks->active.rate = blocks->audio->getStreamSampleRate();
  if (blocks->audio->startStream() != RTAUDIO_NO_ERROR) {
    std::fprintf(stderr, "stride: audio: %s\n",
                 blocks->audio->getErrorText().c_str());
    blocks->audio->closeStream();
    return STRIDE_HOST_ERROR;
  }
  return STRIDE_HOST_OK;
}

int stop(void *instance) {
  auto *blocks = static_cast<AudioBlocks *>(instance);
  if (!blocks->audio) {
    return STRIDE_HOST_OK;
  }
  if (blocks->audio->isStreamRunning()) {
    blocks->audio->stopStream(); // returns after the callback has finished
  }
  if (blocks->audio->isStreamOpen()) {
    blocks->audio->closeStream();
  }
  return STRIDE_HOST_OK;
}

double *settingField(Settings &s, const char *setting) {
  if (!setting) {
    return nullptr;
  }
  if (std::strcmp(setting, "_AudioDeviceRate") == 0) return &s.rate;
  if (std::strcmp(setting, "_AudioBufferSize") == 0) return &s.bufferSize;
  if (std::strcmp(setting, "_AudioDeviceIndex") == 0) return &s.device;
  if (std::strcmp(setting, "_AudioNumInputChannels") == 0) return &s.inChannels;
  if (std::strcmp(setting, "_AudioNumOutputChannels") == 0) return &s.outChannels;
  if (std::strcmp(setting, "_FlushDenormals") == 0) return &s.flushDenormals;
  return nullptr;
}

int configure(void *instance, const char *setting, double value) {
  auto *blocks = static_cast<AudioBlocks *>(instance);
  double *field = settingField(blocks->settings, setting);
  if (!field) {
    return STRIDE_HOST_NO_SETTING;
  }
  if (value < -1 || (field != &blocks->settings.device && value < 0)) {
    return STRIDE_HOST_OUT_OF_RANGE;
  }
  if (field == &blocks->settings.flushDenormals &&
      ((value != 0.0 && value != 1.0) ||
       (value == 1.0 && !stride_host_can_flush_denormals()))) {
    return STRIDE_HOST_OUT_OF_RANGE;
  }
  *field = value;
  return STRIDE_HOST_OK;
}

int status(void *instance, const char *setting, double *value) {
  auto *blocks = static_cast<AudioBlocks *>(instance);
  if (!setting) {
    return STRIDE_HOST_NO_SETTING;
  }
  const bool running = blocks->audio && blocks->audio->isStreamRunning();
  if (std::strcmp(setting, "running") == 0) {
    *value = running ? 1.0 : 0.0;
    return STRIDE_HOST_OK;
  }
  if (std::strcmp(setting, "_AudioBlockSize") == 0) {
    *value = blocks->blockSize;
    return STRIDE_HOST_OK;
  }
  // The domain's own rate: blocks per second
  if (std::strcmp(setting, "rate") == 0) {
    const double rate = running ? blocks->active.rate : blocks->settings.rate;
    *value = rate / blocks->blockSize;
    return STRIDE_HOST_OK;
  }
  double *field = settingField(blocks->active, setting);
  if (!field) {
    return STRIDE_HOST_NO_SETTING;
  }
  *value = *field;
  return STRIDE_HOST_OK;
}

void destroy(void *instance) {
  stop(instance);
  delete static_cast<AudioBlocks *>(instance);
}

const StrideDriver kDriver = {"rtaudio", create, start,   stop,
                              configure, status, destroy, nullptr};
const bool kRegistered = (stride_host_register_driver(&kDriver), true);

bool inFrame(int frame) {
  return g_blocks && frame >= 0 &&
         static_cast<unsigned>(frame) < g_blocks->blockSize;
}

} // namespace

// The audio domain's tickFunction: the next frame of the block
extern "C" void __stride_audio_next_frame(void) {
  if (g_blocks) {
    ++g_blocks->frame;
  }
}

// AudioIn and AudioOut (the framework's Audio.stride): the current frame
extern "C" double __stride_audio_in(int32_t channel) {
  if (!g_blocks || !inFrame(g_blocks->frame) || channel < 0 ||
      static_cast<unsigned>(channel) >= g_blocks->ins) {
    return 0.0;
  }
  return g_blocks->inBlock[g_blocks->frame * g_blocks->ins + channel];
}

extern "C" void __stride_audio_out(int32_t channel, double value) {
  if (!g_blocks || !inFrame(g_blocks->frame) || channel < 0 ||
      static_cast<unsigned>(channel) >= g_blocks->outs) {
    return;
  }
  g_blocks->outBlock[g_blocks->frame * g_blocks->outs + channel] =
      static_cast<float>(value);
}

// AudioBlockRead and AudioBlockWrite: any frame of the block
extern "C" double __stride_audio_block_read(int32_t channel, int32_t frame) {
  if (!inFrame(frame) || channel < 0 ||
      static_cast<unsigned>(channel) >= g_blocks->ins) {
    return 0.0;
  }
  return g_blocks->inBlock[frame * g_blocks->ins + channel];
}

extern "C" void __stride_audio_block_write(int32_t channel, int32_t frame,
                                           double value) {
  if (!inFrame(frame) || channel < 0 ||
      static_cast<unsigned>(channel) >= g_blocks->outs) {
    return;
  }
  g_blocks->outBlock[frame * g_blocks->outs + channel] =
      static_cast<float>(value);
}
