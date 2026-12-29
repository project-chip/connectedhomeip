/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *    All rights reserved.
 *
 *    Licensed under the Apache License, Version 2.0 (the "License");
 *    you may not use this file except in compliance with the License.
 *    You may obtain a copy of the License at
 *
 *        http://www.apache.org/licenses/LICENSE-2.0
 *
 *    Unless required by applicable law or agreed to in writing, software
 *    distributed under the License is distributed on an "AS IS" BASIS,
 *    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *    See the License for the specific language governing permissions and
 *    limitations under the License.
 */

#include "AllDevicesLighting.h"
#include "AllDevicesLightOutput.h"

#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT
#include <device/capabilities/on-off-load/impl/LoggingOnOffDelegate.h>
#include <device/types/on-off-light/OnOffLight.h>
#endif
#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT
#include <device/types/dimmable-light/DimmableLight.h>
#endif
#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT || ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
#include <device/capabilities/dimmable-load/impl/LoggingDimmableDelegate.h>
#endif
#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
#include "ColorFormat.h"
#include <device/capabilities/color-light/impl/ColorConverter.h>
#endif
#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT
#include <device/types/color-temperature-light/ColorTemperatureLight.h>
#endif
#if ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
#include <device/types/extended-color-light/ExtendedColorLight.h>
#endif
#include <lib/support/CodeUtils.h>
#include <utility>

namespace chip {
namespace app {
namespace all_devices {
namespace {

Clusters::OnOffLightingCluster * gOnOffCluster = nullptr;

#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT
class TelinkOnOffLight : private LoggingOnOffDelegate, public OnOffLight
{
public:
    explicit TelinkOnOffLight(const Context & context) : OnOffLight(*this, *this, context.identifyDelegate, context) {}

private:
    void OnOffStartup(bool on) override
    {
        LoggingOnOffDelegate::OnOffStartup(on);
        SetLightOutput(on, kMaxLightLevel);
    }

    void OnOnOffChanged(bool on) override
    {
        LoggingOnOffDelegate::OnOnOffChanged(on);
        SetLightOutput(on, kMaxLightLevel);
    }
};
#endif

#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT
class TelinkDimmableLight : private LoggingDimmableDelegate, public DimmableLight
{
public:
    TelinkDimmableLight(const Context & context, const Config & config) :
        DimmableLight(context,
                      Delegates{
                          .onOff        = *this,
                          .levelControl = *this,
                          .effect       = *this,
                          .identify     = context.identifyDelegate,
                      },
                      config)
    {}

private:
    void OnOffStartup(bool on) override
    {
        LoggingOnOffDelegate::OnOffStartup(on);
        mOn = on;
        SetLightOutput(mOn, mLevel);
    }

    void OnOnOffChanged(bool on) override
    {
        LoggingOnOffDelegate::OnOnOffChanged(on);
        mOn = on;
        SetLightOutput(mOn, mLevel);
    }

    void OnLevelChanged(uint8_t level) override
    {
        LoggingDimmableDelegate::OnLevelChanged(level);
        mLevel = level;
        SetLightOutput(mOn, mLevel);
    }

    bool mOn       = false;
    uint8_t mLevel = 0;
};
#endif

template <typename Light, typename Getter, typename... Args>
DeviceRegistrationEntry MakeLightingDevice(Getter getter, Args &&... args)
{
    auto created =
        NoHooksDeviceFactory::MakeDevice<Light, DeviceRegistrationEntryOfConcreteType<Light>>(std::forward<Args>(args)...);
    auto * light                       = created.device.get();
    created.afterDeviceRegistration    = [light, getter]() { gOnOffCluster = &(light->*getter)(); };
    created.beforeDeviceUnregistration = []() { gOnOffCluster = nullptr; };
    return DeviceRegistrationEntry(std::move(created));
}

#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
class TelinkColorLightDriver : public LoggingDimmableDelegate, public ColorConverter
{
public:
    void SetColorCluster(Clusters::ColorControlCluster * cluster) { mColorCluster = cluster; }

    void SyncColor()
    {
        VerifyOrReturn(mColorCluster != nullptr);
        using Clusters::ColorControl::EnhancedColorModeEnum;
        switch (mColorCluster->GetEnhancedColorMode())
        {
        case EnhancedColorModeEnum::kCurrentXAndCurrentY:
            OnColorXYChanged(mColorCluster->CurrentX(), mColorCluster->CurrentY(), false);
            break;
        case EnhancedColorModeEnum::kCurrentHueAndCurrentSaturation:
            OnColorHSChanged(mColorCluster->CurrentHue(), mColorCluster->Saturation(), false);
            break;
        case EnhancedColorModeEnum::kEnhancedCurrentHueAndCurrentSaturation:
            OnEnhancedHueChanged(mColorCluster->EnhancedHue(), false);
            break;
        case EnhancedColorModeEnum::kColorTemperatureMireds:
            OnColorCTChanged(mColorCluster->ColorTempMireds(), false);
            break;
        default:
            break;
        }
    }

private:
    enum class ColorMode
    {
        XY,
        HSV,
        CT,
    };

    void OnOffStartup(bool on) override
    {
        LoggingOnOffDelegate::OnOffStartup(on);
        mOn = on;
        UpdateLight();
    }

    void OnOnOffChanged(bool on) override
    {
        LoggingOnOffDelegate::OnOnOffChanged(on);
        mOn = on;
        UpdateLight();
    }

    void OnLevelChanged(uint8_t level) override
    {
        LoggingDimmableDelegate::OnLevelChanged(level);
        mLevel = level;
        UpdateLight();
    }

    void OnColorXYChanged(uint16_t x, uint16_t y, bool) override
    {
        mXY        = { x, y };
        mColorMode = ColorMode::XY;
        UpdateLight();
    }

    void OnColorHSChanged(uint8_t hue, uint8_t sat, bool) override
    {
        mHue        = static_cast<float>(hue) / kHueScale;
        mSaturation = sat;
        mColorMode  = ColorMode::HSV;
        UpdateLight();
    }

    void OnEnhancedHueChanged(uint16_t hue, bool) override
    {
        mHue = static_cast<float>(hue) / kEnhancedHueScale;
        if (mColorCluster != nullptr)
        {
            mSaturation = mColorCluster->Saturation();
        }
        mColorMode = ColorMode::HSV;
        UpdateLight();
    }

    void OnColorCTChanged(uint16_t mireds, bool) override
    {
        mCT        = { mireds };
        mColorMode = ColorMode::CT;
        UpdateLight();
    }

    static constexpr float kHueScale         = 254.0f;
    static constexpr float kEnhancedHueScale = 65536.0f;

    RgbColor_t ConvertHSToRgb() const
    {
        const float sector     = mHue * 6.0f;
        const auto index       = static_cast<uint8_t>(sector);
        const float fraction   = sector - index;
        const float saturation = static_cast<float>(mSaturation) / kHueScale;
        const auto low         = static_cast<uint8_t>(mLevel * (1.0f - saturation) + 0.5f);
        const auto falling     = static_cast<uint8_t>(mLevel * (1.0f - saturation * fraction) + 0.5f);
        const auto rising      = static_cast<uint8_t>(mLevel * (1.0f - saturation * (1.0f - fraction)) + 0.5f);

        switch (index % 6)
        {
        case 0:
            return { mLevel, rising, low };
        case 1:
            return { falling, mLevel, low };
        case 2:
            return { low, mLevel, rising };
        case 3:
            return { low, falling, mLevel };
        case 4:
            return { rising, low, mLevel };
        default:
            return { mLevel, low, falling };
        }
    }

    void UpdateLight()
    {
#if CONFIG_PWM || CONFIG_WS2812_STRIP_GPIO_TELINK
        RgbColor_t rgb = {};
        if (mOn)
        {
            switch (mColorMode)
            {
            case ColorMode::XY: {
                float r, g, b;
                ConvertXYToRgb(mXY.x, mXY.y, r, g, b);
                rgb = { static_cast<uint8_t>(r * mLevel + 0.5f), static_cast<uint8_t>(g * mLevel + 0.5f),
                        static_cast<uint8_t>(b * mLevel + 0.5f) };
                break;
            }
            case ColorMode::HSV:
                rgb = ConvertHSToRgb();
                break;
            case ColorMode::CT:
                if (mCT.ctMireds != 0)
                {
                    rgb   = CTToRgb(mCT);
                    rgb.r = static_cast<uint8_t>(static_cast<uint32_t>(rgb.r) * mLevel / kMaxLightLevel);
                    rgb.g = static_cast<uint8_t>(static_cast<uint32_t>(rgb.g) * mLevel / kMaxLightLevel);
                    rgb.b = static_cast<uint8_t>(static_cast<uint32_t>(rgb.b) * mLevel / kMaxLightLevel);
                }
                break;
            }
        }
        PwmManager::getInstance().setPwm(PwmManager::EAppPwm_Red, static_cast<uint32_t>(rgb.r) * 1000 / UINT8_MAX);
        PwmManager::getInstance().setPwm(PwmManager::EAppPwm_Green, static_cast<uint32_t>(rgb.g) * 1000 / UINT8_MAX);
        PwmManager::getInstance().setPwm(PwmManager::EAppPwm_Blue, static_cast<uint32_t>(rgb.b) * 1000 / UINT8_MAX);
#else
        SetLightOutput(mOn, mLevel);
#endif
    }

    Clusters::ColorControlCluster * mColorCluster = nullptr;
    bool mOn                                      = false;
    uint8_t mLevel                                = 0;
    ColorMode mColorMode                          = ColorMode::XY;
    XyColor_t mXY                                 = {};
    float mHue                                    = 0.0f;
    uint8_t mSaturation                           = 0;
    CtColor_t mCT                                 = {};
};

TelinkColorLightDriver * gColorLightDriver = nullptr;

template <typename Light>
class TelinkColorLight : private TelinkColorLightDriver, public Light
{
public:
    TelinkColorLight(const ColorLight::Context & context, Clusters::IdentifyDelegate & identifyDelegate) :
        Light(
            ColorLight::Delegates{
                .onOff        = *this,
                .levelControl = *this,
                .effect       = *this,
                .color        = *this,
                .identify     = identifyDelegate,
            },
            context)
    {}

    CHIP_ERROR Register(EndpointId endpoint, CodeDrivenDataModelProvider & provider, EndpointComposition composition = {}) override
    {
        ReturnErrorOnFailure(Light::Register(endpoint, provider, composition));
        SetColorCluster(&this->GetColorControlCluster());
        gColorLightDriver = this;
        return CHIP_NO_ERROR;
    }

    void Unregister(CodeDrivenDataModelProvider & provider) override
    {
        gColorLightDriver = nullptr;
        SetColorCluster(nullptr);
        Light::Unregister(provider);
    }
};
#endif

} // namespace

void RegisterLightingDevices(NoHooksDeviceFactory & deviceFactory, Credentials::GroupDataProvider & groupDataProvider,
                             FabricTable & fabricTable, TimerDelegate & timerDelegate,
                             Clusters::IdentifyDelegate & identifyDelegate)
{
    gOnOffCluster = nullptr;
#if ALL_DEVICES_ENABLE_ON_OFF_LIGHT
    deviceFactory.RegisterCreator("on-off-light", [&groupDataProvider, &fabricTable, &timerDelegate, &identifyDelegate]() {
        return MakeLightingDevice<TelinkOnOffLight>(&OnOffLoad::OnOffCluster,
                                                    TelinkOnOffLight::Context{
                                                        .groupDataProvider = groupDataProvider,
                                                        .fabricTable       = fabricTable,
                                                        .timerDelegate     = timerDelegate,
                                                        .identifyDelegate  = identifyDelegate,
                                                    });
    });
#endif
#if ALL_DEVICES_ENABLE_DIMMABLE_LIGHT
    deviceFactory.RegisterCreator("dimmable-light", [&groupDataProvider, &fabricTable, &timerDelegate, &identifyDelegate]() {
        return MakeLightingDevice<TelinkDimmableLight>(
            &DimmableLoad::OnOffCluster,
            TelinkDimmableLight::Context{
                .groupDataProvider = groupDataProvider,
                .fabricTable       = fabricTable,
                .timerDelegate     = timerDelegate,
                .identifyDelegate  = identifyDelegate,
            },
            DimmableLoad::Config{ .levelControl = DimmableLoad::LevelControlConfig::CiPicsDefaults() });
    });
#endif
#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT
    deviceFactory.RegisterCreator(
        "color-temperature-light", [&groupDataProvider, &fabricTable, &timerDelegate, &identifyDelegate]() {
            return MakeLightingDevice<TelinkColorLight<ColorTemperatureLight>>(&ColorLight::GetOnOffCluster,
                                                                               ColorLight::Context{
                                                                                   .groupDataProvider = groupDataProvider,
                                                                                   .fabricTable       = fabricTable,
                                                                                   .timerDelegate     = timerDelegate,
                                                                               },
                                                                               identifyDelegate);
        });
#endif
#if ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
    deviceFactory.RegisterCreator("extended-color-light", [&groupDataProvider, &fabricTable, &timerDelegate, &identifyDelegate]() {
        return MakeLightingDevice<TelinkColorLight<ExtendedColorLight>>(&ColorLight::GetOnOffCluster,
                                                                        ColorLight::Context{
                                                                            .groupDataProvider = groupDataProvider,
                                                                            .fabricTable       = fabricTable,
                                                                            .timerDelegate     = timerDelegate,
                                                                        },
                                                                        identifyDelegate);
    });
#endif
}

#if ALL_DEVICES_ENABLE_COLOR_TEMPERATURE_LIGHT || ALL_DEVICES_ENABLE_EXTENDED_COLOR_LIGHT
void InitLightingColor()
{
    if (gColorLightDriver != nullptr)
    {
        gColorLightDriver->SyncColor();
    }
}
#endif

void HandleLightingAction()
{
    if (gOnOffCluster != nullptr)
    {
        LogErrorOnFailure(gOnOffCluster->SetOnOff(!gOnOffCluster->GetOnOff()));
    }
}

} // namespace all_devices
} // namespace app
} // namespace chip
