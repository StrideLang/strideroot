/*
    Stride desktop runtime: the "rtaudio" driver.

    Runs a domain (the audio domain) in RtAudio's callback, once per frame.
    AudioIn and AudioOut read and write the current frame through
    __stride_audio_in and __stride_audio_out.

    Settings (DomainConfigure), applied when the domain starts:
      _AudioDeviceRate, _AudioBufferSize, _AudioDeviceIndex (-1: default),
      _AudioNumInputChannels, _AudioNumOutputChannels

    Copyright (C) 2022-2026 Andres Cabrera
    Licensed under the terms of the GNU Affero General Public License v3.
*/

#include "stride_host.h"

#include <RtAudio.h>

#include <cstdio>
#include <cstring>
#include <memory>

namespace {

// The frame the audio domain's process is working on
thread_local const float *g_in = nullptr;
thread_local float *g_out = nullptr;
thread_local unsigned g_inChannels = 0;
thread_local unsigned g_outChannels = 0;

struct Settings {
  double rate = 48000;
  double bufferSize = 256;
  double device = -1;
  double inChannels = 0;
  double outChannels = 2;
};

struct AudioDomain {
  const StrideDomainInfo *domain = nullptr;
  void *state = nullptr;
  Settings settings; // applied on the next start
  Settings active;   // of the open stream
  std::unique_ptr<RtAudio> audio;
};

int callback(void *outputBuffer, void *inputBuffer, unsigned int frames,
             double, RtAudioStreamStatus, void *userData) {
  auto *audio = static_cast<AudioDomain *>(userData);
  const unsigned ins = static_cast<unsigned>(audio->active.inChannels);
  const unsigned outs = static_cast<unsigned>(audio->active.outChannels);
  const float *in = static_cast<const float *>(inputBuffer);
  float *out = static_cast<float *>(outputBuffer);
  g_inChannels = in ? ins : 0;
  g_outChannels = out ? outs : 0;
  for (unsigned i = 0; i < frames; ++i) {
    g_in = in ? in + i * ins : nullptr;
    g_out = out ? out + i * outs : nullptr;
    if (g_out) {
      std::memset(g_out, 0, outs * sizeof(float));
    }
    audio->domain->process(audio->state);
  }
  g_in = nullptr;
  g_out = nullptr;
  return 0;
}

int create(const StrideDomainInfo *domain, void *state, void **instance) {
  auto *audio = new AudioDomain;
  audio->domain = domain;
  audio->state = state;
  if (domain->default_rate > 0) {
    audio->settings.rate = domain->default_rate;
  }
  *instance = audio;
  return STRIDE_HOST_OK;
}

int start(void *instance) {
  auto *audio = static_cast<AudioDomain *>(instance);
  if (audio->audio && audio->audio->isStreamRunning()) {
    return STRIDE_HOST_OK;
  }
  if (audio->audio && audio->audio->isStreamOpen()) {
    audio->audio->closeStream();
  }
  audio->audio = std::make_unique<RtAudio>();
  audio->audio->showWarnings(false);
  if (audio->audio->getDeviceCount() == 0) {
    std::fprintf(stderr, "stride: no audio devices\n");
    return STRIDE_HOST_ERROR;
  }
  const Settings &s = audio->settings;
  RtAudio::StreamParameters outParams;
  RtAudio::StreamParameters inParams;
  outParams.deviceId = s.device >= 0 ? static_cast<unsigned>(s.device)
                                     : audio->audio->getDefaultOutputDevice();
  outParams.nChannels = static_cast<unsigned>(s.outChannels);
  inParams.deviceId = s.device >= 0 ? static_cast<unsigned>(s.device)
                                    : audio->audio->getDefaultInputDevice();
  inParams.nChannels = static_cast<unsigned>(s.inChannels);
  unsigned int frames = static_cast<unsigned>(s.bufferSize);
  audio->active = s;
  RtAudioErrorType err = audio->audio->openStream(
      s.outChannels > 0 ? &outParams : nullptr,
      s.inChannels > 0 ? &inParams : nullptr, RTAUDIO_FLOAT32,
      static_cast<unsigned>(s.rate), &frames, &callback, audio);
  if (err != RTAUDIO_NO_ERROR) {
    std::fprintf(stderr, "stride: audio: %s\n",
                 audio->audio->getErrorText().c_str());
    return STRIDE_HOST_ERROR;
  }
  audio->active.bufferSize = frames;
  audio->active.rate = audio->audio->getStreamSampleRate();
  if (audio->audio->startStream() != RTAUDIO_NO_ERROR) {
    std::fprintf(stderr, "stride: audio: %s\n",
                 audio->audio->getErrorText().c_str());
    audio->audio->closeStream();
    return STRIDE_HOST_ERROR;
  }
  return STRIDE_HOST_OK;
}

int stop(void *instance) {
  auto *audio = static_cast<AudioDomain *>(instance);
  if (!audio->audio) {
    return STRIDE_HOST_OK;
  }
  if (audio->audio->isStreamRunning()) {
    audio->audio->stopStream(); // returns after the callback has finished
  }
  if (audio->audio->isStreamOpen()) {
    audio->audio->closeStream();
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
  return nullptr;
}

int configure(void *instance, const char *setting, double value) {
  auto *audio = static_cast<AudioDomain *>(instance);
  double *field = settingField(audio->settings, setting);
  if (!field) {
    return STRIDE_HOST_NO_SETTING;
  }
  if (value < -1 || (field != &audio->settings.device && value < 0)) {
    return STRIDE_HOST_OUT_OF_RANGE;
  }
  *field = value;
  return STRIDE_HOST_OK;
}

int status(void *instance, const char *setting, double *value) {
  auto *audio = static_cast<AudioDomain *>(instance);
  if (setting && std::strcmp(setting, "running") == 0) {
    *value = audio->audio && audio->audio->isStreamRunning() ? 1.0 : 0.0;
    return STRIDE_HOST_OK;
  }
  double *field = settingField(audio->active, setting);
  if (!field) {
    return STRIDE_HOST_NO_SETTING;
  }
  *value = *field;
  return STRIDE_HOST_OK;
}

void destroy(void *instance) {
  stop(instance);
  delete static_cast<AudioDomain *>(instance);
}

const StrideDriver kDriver = {"rtaudio", create, start,   stop,
                              configure, status, destroy, nullptr};
const bool kRegistered = (stride_host_register_driver(&kDriver), true);

} // namespace

// Called by AudioIn and AudioOut (the framework's Audio.stride) from the
// audio domain's process.
extern "C" double __stride_audio_in(int32_t channel) {
  if (!g_in || channel < 0 || static_cast<unsigned>(channel) >= g_inChannels) {
    return 0.0;
  }
  return g_in[channel];
}

extern "C" void __stride_audio_out(int32_t channel, double value) {
  if (!g_out || channel < 0 ||
      static_cast<unsigned>(channel) >= g_outChannels) {
    return;
  }
  g_out[channel] = static_cast<float>(value);
}
