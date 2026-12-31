// SPDX-License-Identifier: Apache-2.0
#include "Suspend.h"

#include <android-base/logging.h>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <hardware_legacy/power.h>
#include <linux/apm_bios.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
using android::base::unique_fd;

template <typename T>
bool resolve(void* library, const char* name, T& function) {
    function = reinterpret_cast<T>(dlsym(library, name));
    if (!function) LOG(ERROR) << name << ": " << dlerror();
    return function != nullptr;
}

bool sendPowerKey() {
    DIR* dir = opendir("/dev/input");
    if (!dir) return false;
    unique_fd ir;
    while (auto* entry = readdir(dir)) {
        if (strncmp(entry->d_name, "event", 5) != 0) continue;
        unique_fd fd(openat(dirfd(dir), entry->d_name, O_RDWR | O_CLOEXEC | O_NOFOLLOW));
        char name[128] = {};
        if (fd.get() >= 0 && ioctl(fd.get(), EVIOCGNAME(sizeof(name)), name) > 0 &&
            strcmp(name, "MStar Smart TV IR Receiver") == 0) {
            ir = std::move(fd);
            break;
        }
    }
    closedir(dir);
    if (ir.get() < 0) return false;
    const input_event events[] = {
        {{}, EV_MSC, MSC_SCAN, 0xff},
        {{}, EV_KEY, KEY_POWER, 1},
        {{}, EV_SYN, SYN_REPORT, 0},
        {{}, EV_KEY, KEY_POWER, 0},
        {{}, EV_SYN, SYN_REPORT, 0},
    };
    return TEMP_FAILURE_RETRY(write(ir.get(), events, sizeof(events))) == sizeof(events);
}
}  // namespace

bool Suspend::init() {
    void* mi = dlopen("libmi3.so", RTLD_NOW | RTLD_LOCAL);
    if (!mi) {
        LOG(ERROR) << dlerror();
        return false;
    }
    void* display = dlopen("libmmdisp.so", RTLD_NOW | RTLD_LOCAL);
    if (!display) {
        LOG(ERROR) << dlerror();
        return false;
    }
    if (!resolve(mi, "MI_SYS_Init", sysInit_) || !resolve(mi, "MI_AOUT_Init", audioInit_) ||
        !resolve(mi, "mi_aout_StrSuspend", audioSuspend_) ||
        !resolve(mi, "mi_aout_StrResume", audioResume_) ||
        !resolve(mi, "MI_PM_GetHandle", pmGetHandle_) || !resolve(mi, "MI_PM_Open", pmOpen_) ||
        !resolve(mi, "MI_PM_GetAttr", pmGetAttr_) ||
        !resolve(display, "MS_HIDL_Video_Disp_Init", displayInit_) ||
        !resolve(display, "MS_HIDL_Video_Disp_Set_Cmd", displayCommand_)) return false;

    // FG95 ARM32 MI init blocks; result 2 means already initialized.
    uint32_t sys[24] = {};
    uint8_t audio = 0;
    int result = sysInit_(sys);
    if (result == 0 || result == 2) result = audioInit_(&audio);
    if (result != 0 && result != 2) {
        LOG(ERROR) << "MI initialization failed: " << result;
        return false;
    }
    // HIDL service discovery can block longer than the APM ACK deadline.
    displayInit_(0);
    return true;
}

void Suspend::prepare() {
    // The MStar PM driver's prepare callback loads firmware and can veto suspend.
    audioSuspend_();
    uint8_t releaseVsync = 1;
    displayCommand_(0, 10, &releaseVsync, sizeof(releaseVsync));
    // A second ioctl outside SUSPEND_READ requests a new suspend.
    if (ioctl(apm_.get(), APM_IOC_SUSPEND, 0) < 0) PLOG(ERROR) << "APM suspend ACK";
}

bool Suspend::shouldWake() {
    if (access("/mnt/vendor/tmp/dtv_svc_is_ready", F_OK) == 0) return false;
    uint8_t config = 0;
    uint32_t handle = 0, source = 0;
    if ((pmGetHandle_(&config, &handle) && pmOpen_(&config, &handle)) ||
        pmGetAttr_(handle, 0, nullptr, &source)) {
        LOG(ERROR) << "Cannot query PM wake source";
        return false;
    }
    if (source != 1 && source != 5 && source != 44) return false;
    unique_fd state(open("/sys/power/state_entering", O_RDONLY | O_CLOEXEC));
    char entering;
    return state.get() >= 0 && TEMP_FAILURE_RETRY(read(state.get(), &entering, 1)) == 1 &&
           entering == '0';
}

void Suspend::resume() {
    audioResume_();
    constexpr char tag[] = "Mstar_APM_RESUME";
    const bool locked = acquire_wake_lock(PARTIAL_WAKE_LOCK, tag) == 0;
    if (!locked) LOG(ERROR) << "Cannot acquire resume wake lock";
    if (shouldWake()) {
        if (sendPowerKey()) {
            // Match the vendor wake-lock window while Android dispatches KEY_POWER.
            usleep(500000);
        } else {
            LOG(ERROR) << "Cannot send IR wake event";
        }
    }
    if (locked && release_wake_lock(tag)) LOG(ERROR) << "Cannot release resume wake lock";
}

void Suspend::run() {
    // Opening for write enrolls us in the kernel's five-second ACK deadline.
    apm_.reset(open("/dev/apm_bios", O_RDWR | O_CLOEXEC));
    if (apm_.get() < 0) {
        PLOG(ERROR) << "open apm_bios";
        return;
    }
    apm_event_t event;
    while (TEMP_FAILURE_RETRY(read(apm_.get(), &event, sizeof(event))) == sizeof(event)) {
        if (event == APM_USER_SUSPEND) prepare();
        if (event == APM_NORMAL_RESUME) resume();
    }
    LOG(ERROR) << "APM event stream ended";
}
