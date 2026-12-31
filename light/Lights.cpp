// SPDX-License-Identifier: Apache-2.0
#include <aidl/android/hardware/light/BnLights.h>
#include <android-base/file.h>
#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <fcntl.h>
#include <unistd.h>

namespace {
using namespace aidl::android::hardware::light;
using ndk::ScopedAStatus;

constexpr char kPanel[] = "/sys/devices/backlight/panel_brightness";
constexpr char kEnable[] = "/sys/devices/backlight/backlight/backlight/brightness";
constexpr int kBacklight = 0;

constexpr int luminance(uint32_t color) {
    return (77 * ((color >> 16) & 255) + 150 * ((color >> 8) & 255) +
            29 * (color & 255)) >> 8;
}

bool writeValue(const char* path, int value) {
    android::base::unique_fd fd(TEMP_FAILURE_RETRY(open(path, O_WRONLY | O_CLOEXEC)));
    return fd.ok() && android::base::WriteStringToFd(std::to_string(value), fd);
}

class Lights final : public BnLights {
    ScopedAStatus getLights(std::vector<HwLight>* lights) override {
        HwLight panel;
        panel.id = kBacklight;
        panel.ordinal = 1;
        panel.type = LightType::BACKLIGHT;
        *lights = {panel};
        return ScopedAStatus::ok();
    }

    ScopedAStatus setLightState(int32_t id, const HwLightState& state) override {
        if (id != kBacklight) {
            return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
        }

        const int level = luminance(state.color);
        // Android reserves zero for off. Panel PWM zero is the minimum lit level.
        const bool pwmOk = !level || writeValue(kPanel, ((level - 1) * 100 + 127) / 254);
        if (!pwmOk) {
            PLOG(ERROR) << kPanel;
        }
        std::string enabled;
        if (!android::base::ReadFileToString(kEnable, &enabled) ||
            (enabled != (level ? "1\n" : "0\n") && !writeValue(kEnable, level != 0))) {
            PLOG(ERROR) << kEnable;
            return ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
        }
        return pwmOk ? ScopedAStatus::ok()
                     : ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
};
}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    auto service = ndk::SharedRefBase::make<Lights>();
    const std::string instance = std::string(Lights::descriptor) + "/default";
    CHECK_EQ(STATUS_OK, AServiceManager_addService(service->asBinder().get(), instance.c_str()));
    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;
}
