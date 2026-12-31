// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <android-base/unique_fd.h>
#include <cstdint>

class Suspend {
  public:
    bool init();
    void run();

  private:
    void prepare();
    void resume();
    bool shouldWake();

    android::base::unique_fd apm_;
    int (*sysInit_)(void*) = nullptr;
    int (*audioInit_)(void*) = nullptr;
    void (*audioSuspend_)() = nullptr;
    void (*audioResume_)() = nullptr;
    int (*pmGetHandle_)(void*, uint32_t*) = nullptr;
    int (*pmOpen_)(void*, uint32_t*) = nullptr;
    int (*pmGetAttr_)(uint32_t, int, void*, uint32_t*) = nullptr;
    void (*displayInit_)(int) = nullptr;
    void (*displayCommand_)(int, int, void*, int) = nullptr;
};
