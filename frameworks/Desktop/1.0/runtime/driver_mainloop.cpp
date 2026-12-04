/*
    Stride desktop runtime: the "mainLoop" driver.

    Runs a domain (the loop domain, rate 0) on the main thread, as often as
    it can, until the program is asked to quit.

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
};

int create(const StrideDomainInfo *domain, void *state, void **instance) {
  *instance = new MainLoop{domain, state};
  return STRIDE_HOST_OK;
}

// The loop runs on the main thread from stride_host_run_main; stopping it
// pauses it (it keeps the thread) until it is started again.
int start(void *instance) {
  static_cast<MainLoop *>(instance)->paused.store(false);
  return STRIDE_HOST_OK;
}

int stop(void *instance) {
  static_cast<MainLoop *>(instance)->paused.store(true);
  return STRIDE_HOST_OK;
}

int status(void *instance, const char *setting, double *value) {
  if (setting && std::strcmp(setting, "running") == 0) {
    *value = static_cast<MainLoop *>(instance)->paused.load() ? 0.0 : 1.0;
    return STRIDE_HOST_OK;
  }
  return STRIDE_HOST_NO_SETTING;
}

void destroy(void *instance) { delete static_cast<MainLoop *>(instance); }

void run(void *instance) {
  auto *loop = static_cast<MainLoop *>(instance);
  while (!stride_host_quit_requested()) {
    if (loop->paused.load()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    loop->domain->process(loop->state);
    // Rate 0 is "as often as possible"; let other threads in
    std::this_thread::yield();
  }
}

const StrideDriver kDriver = {"mainLoop", create, start,   stop,
                              nullptr,    status, destroy, run};
const bool kRegistered = (stride_host_register_driver(&kDriver), true);

} // namespace
