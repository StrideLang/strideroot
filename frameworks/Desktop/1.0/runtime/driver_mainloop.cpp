/*
    Stride desktop runtime: the "mainLoop" driver.

    Runs a domain (the loop domain, rate 0) on the main thread, as often as
    it can, until the program is asked to quit. With _FlushDenormals on, the
    main thread treats subnormal numbers as zero while it runs the domain,
    and gets its own mode back when run returns.

    Copyright (C) 2022-2026 Andres Cabrera
    Licensed under the terms of the GNU Affero General Public License v3.
*/

#include "stride_host.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

namespace {

struct MainLoop {
  const StrideDomainInfo *domain;
  void *state;
  std::atomic<bool> paused{false};
  std::atomic<bool> flush{false}; // _FlushDenormals, applied on start
  bool pendingFlush = false;
};

int create(const StrideDomainInfo *domain, void *state, void **instance) {
  *instance = new MainLoop{domain, state};
  return STRIDE_HOST_OK;
}

// The loop runs on the main thread from stride_host_run_main; stopping it
// pauses it (it keeps the thread) until it is started again.
int start(void *instance) {
  auto *loop = static_cast<MainLoop *>(instance);
  loop->flush.store(loop->pendingFlush);
  loop->paused.store(false);
  return STRIDE_HOST_OK;
}

int stop(void *instance) {
  static_cast<MainLoop *>(instance)->paused.store(true);
  return STRIDE_HOST_OK;
}

int configure(void *instance, const char *setting, double value) {
  if (setting && std::strcmp(setting, "_FlushDenormals") == 0) {
    if ((value != 0.0 && value != 1.0) ||
        (value == 1.0 && !stride_host_can_flush_denormals())) {
      return STRIDE_HOST_OUT_OF_RANGE;
    }
    static_cast<MainLoop *>(instance)->pendingFlush = value == 1.0;
    return STRIDE_HOST_OK;
  }
  return STRIDE_HOST_NO_SETTING;
}

int status(void *instance, const char *setting, double *value) {
  auto *loop = static_cast<MainLoop *>(instance);
  if (setting && std::strcmp(setting, "running") == 0) {
    *value = loop->paused.load() ? 0.0 : 1.0;
    return STRIDE_HOST_OK;
  }
  if (setting && std::strcmp(setting, "_FlushDenormals") == 0) {
    *value = loop->flush.load() ? 1.0 : 0.0;
    return STRIDE_HOST_OK;
  }
  return STRIDE_HOST_NO_SETTING;
}

void destroy(void *instance) { delete static_cast<MainLoop *>(instance); }

void run(void *instance) {
  auto *loop = static_cast<MainLoop *>(instance);
  // The host calls run, not start, to start this domain the first time
  loop->flush.store(loop->pendingFlush);
  // The main thread is the application's: its own mode, saved the first
  // time the loop changes it, comes back at the end
  StrideFloatMode own = {0, 0};
  bool flushing = false;
  while (!stride_host_quit_requested()) {
    if (loop->paused.load()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    // A start can change the mode (DomainConfigure, then DomainStart)
    if (loop->flush.load() != flushing) {
      flushing = loop->flush.load();
      StrideFloatMode previous = stride_host_flush_denormals(flushing ? 1 : 0);
      if (!own.valid) {
        own = previous;
      }
    }
    loop->domain->process(loop->state);
    // Rate 0 is "as often as possible"; let other threads in
    std::this_thread::yield();
  }
  stride_host_restore_float_mode(own);
}

const StrideDriver kDriver = {"mainLoop", create, start,   stop,
                              configure,  status, destroy, run};
const bool kRegistered = (stride_host_register_driver(&kDriver), true);

} // namespace
