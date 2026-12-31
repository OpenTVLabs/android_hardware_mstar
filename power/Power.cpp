// SPDX-License-Identifier: Apache-2.0
#include <aidl/android/hardware/power/BnPower.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include "Suspend.h"

namespace {
using namespace aidl::android::hardware::power;
using ndk::ScopedAStatus;

class Power final : public BnPower {
  public:
    explicit Power(android::base::unique_fd cb) : cb_(std::move(cb)) {}

    ScopedAStatus setMode(Mode mode, bool enabled) override {
        if (mode != Mode::INTERACTIVE) return ScopedAStatus::ok();

        // cb2 calls resume "off" and rejects it if already awake.
        const char* command = enabled ? "off" : "mem";
        const ssize_t n = TEMP_FAILURE_RETRY(write(cb_.get(), command, 3));
        if (n < 0) {
            if (!enabled || errno != EINVAL) PLOG(ERROR) << "cb2: " << command;
        } else if (n != 3) {
            LOG(ERROR) << "cb2: short write for " << command << ": " << n;
        }
        return ScopedAStatus::ok();
    }

    ScopedAStatus isModeSupported(Mode mode, bool* supported) override {
        *supported = mode == Mode::INTERACTIVE;
        return ScopedAStatus::ok();
    }

    ScopedAStatus setBoost(Boost, int32_t) override { return ScopedAStatus::ok(); }

    ScopedAStatus isBoostSupported(Boost, bool* supported) override {
        *supported = false;
        return ScopedAStatus::ok();
    }

  private:
    // Closing cb2 clears driver callback registrations.
    android::base::unique_fd cb_;
};
}  // namespace

int main() {
    android::base::unique_fd cb(TEMP_FAILURE_RETRY(open("/dev/cb2", O_RDWR | O_CLOEXEC)));
    if (cb.get() < 0) {
        PLOG(ERROR) << "open /dev/cb2";
        return EXIT_FAILURE;
    }
    Suspend suspend;
    if (!suspend.init()) return EXIT_FAILURE;
    ABinderProcess_setThreadPoolMaxThreadCount(1);
    auto service = ndk::SharedRefBase::make<Power>(std::move(cb));
    const std::string instance = std::string(Power::descriptor) + "/default";
    CHECK_EQ(STATUS_OK, AServiceManager_addService(service->asBinder().get(), instance.c_str()));
    ABinderProcess_startThreadPool();
    suspend.run();
    return EXIT_FAILURE;
}
