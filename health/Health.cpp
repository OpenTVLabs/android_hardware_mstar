#include "StorageParser.h"

#include <android-base/file.h>
#include <health/utils.h>
#include <health2impl/Health.h>

#include <memory>
#include <string>
#include <utility>

namespace android::hardware::health::V2_1::implementation {

using V2_0::Result;

class MstarHealth final : public Health {
  public:
    using Health::Health;

    Return<void> getStorageInfo(getStorageInfo_cb callback) override {
        const std::string path = "/sys/bus/mmc/devices/mmc0:0001/";
        std::string text;
        uint16_t rev;
        V2_0::StorageInfo info{};
        if (!base::ReadFileToString(path + "rev", &text) || !parseNumbers(text, 16, {&rev}) ||
            (rev != 7 && rev != 8) ||
            !base::ReadFileToString(path + "pre_eol_info", &text) ||
            !parseNumbers(text, 16, {&info.eol}) || info.eol == 0 || info.eol > 3 ||
            !base::ReadFileToString(path + "life_time", &text) ||
            !parseNumbers(text, 16, {&info.lifetimeA, &info.lifetimeB}) ||
            (info.lifetimeA == 0 && info.lifetimeB == 0) ||
            info.lifetimeA > 0x0B || info.lifetimeB > 0x0B) {
            callback(Result::NOT_SUPPORTED, {});
            return Void();
        }
        info.attr = {true, true, "EMMC"};
        info.version = rev == 7 ? "emmc 5.0" : "emmc 5.1";
        callback(Result::SUCCESS, {info});
        return Void();
    }

    Return<void> getDiskStats(getDiskStats_cb callback) override {
        std::string text;
        V2_0::DiskStats stats{};
        if (!base::ReadFileToString("/sys/block/mmcblk0/stat", &text) ||
            !parseNumbers(text, 10,
                          {&stats.reads, &stats.readMerges, &stats.readSectors, &stats.readTicks,
                           &stats.writes, &stats.writeMerges, &stats.writeSectors, &stats.writeTicks,
                           &stats.ioInFlight, &stats.ioTicks, &stats.ioInQueue})) {
            callback(Result::NOT_SUPPORTED, {});
            return Void();
        }
        stats.attr = {true, true, "EMMC"};
        callback(Result::SUCCESS, {stats});
        return Void();
    }

  protected:
    void UpdateHealthInfo(HealthInfo* info) override {
        auto& battery = info->legacy.legacy;
        // FG95 reports fixed charging values on mains even though no battery is installed.
        battery.chargerAcOnline = true;
        battery.batteryPresent = false;
        battery.batteryStatus = V1_0::BatteryStatus::CHARGING;
        battery.batteryHealth = V1_0::BatteryHealth::GOOD;
        battery.batteryLevel = 100;
        battery.batteryVoltage = 45000;
        battery.batteryTemperature = 424;
        battery.batteryFullCharge = 100;
        battery.batteryChargeCounter = 1000;
    }
};

extern "C" IHealth* HIDL_FETCH_IHealth(const char* instance) {
    if (!instance || std::string_view(instance) != "default") return nullptr;
    auto config = std::make_unique<healthd_config>();
    InitHealthdConfig(config.get());
    config->periodic_chores_interval_fast = -1;
    config->periodic_chores_interval_slow = -1;
    return new MstarHealth(std::move(config));
}

}  // namespace android::hardware::health::V2_1::implementation
