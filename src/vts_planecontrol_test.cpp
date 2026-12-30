/**
 *  If not stated otherwise in this file or this component's LICENSE
 *  file the following copyright and licenses apply:
 *
 *  Copyright 2025 RDK Management
 *
 *  Licensed under the Apache License, Version 2.0 (the License);
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *  http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an AS IS BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 */

/**
 * @addtogroup Plane_Control Plane Control Module
 * @{
 */

/**
 * @addtogroup Plane_Control_Halif_Test Plane Control HALIF Tests
 * @{
 */

/**
 * @defgroup Plane_Control_Halif_Test_TestClass Plane Control Test Class
 * @{
 * @parblock
 *
 * ### PlaneControlTest class implementation for Plane Control VTS HALIF AIDL tests :
 *
 * **Pre-Conditions:**  None@n
 * **Dependencies:** IPlaneControl service must be initialized via VTS_PlaneControl_init()@n
 *
 * @endparblock
 */

/**
 * @file vts_planecontrol_test.cpp
 */

#include "vts_planecontrol_test.h"
#include "vts_videosink_helper_functions.h"
#include "vts_videosink_parse_hfp.h"
#include "vts_videosink_test.h"
#include "vts_planecontrol_parse_testconfig.h"
#include "vts_planecontrol_graphicscontroller.h"
#include "vts_videosink.h"
#include "vts_videodecoder.h"
#include "vts_planecontrol.h"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <cerrno>
#include <cinttypes>
#include <stdexcept>

using namespace std;

// Module-level plane index vectors, populated by PlaneControlTest constructor
// and consumed by PlaneControlTest::run().
std::vector<int> videoPlaneIndex;
std::vector<int> graphicsPlaneIndex;
std::vector<com::rdk::hal::planecontrol::SourcePlaneMapping> planeMapping;

/* Graphics plane tests set the plane VISIBLE and commit opaque content. Restore VISIBLE to its
 * default (0, invisible) when the test leaves the scope, on every path (pass, assert, skip), so a
 * later video test is not hidden behind the last graphics frame. */
class GraphicsPlaneVisibleGuard
{
public:
    explicit GraphicsPlaneVisibleGuard(int32_t planeIndex) : mPlaneIndex(planeIndex) {}
    ~GraphicsPlaneVisibleGuard()
    {
        ::com::rdk::hal::PropertyValue propertyValue;
        propertyValue.value = ::com::rdk::hal::PropertyValue::Value::make<
            ::com::rdk::hal::PropertyValue::Value::intValue>(0);
        bool aidl_return = false;
        UT_LOG_INFO("Restoring graphics planeIndex=%d to VISIBLE=0", mPlaneIndex);
        PLANE_CONTROL_SET_PROPERTY_POS(mPlaneIndex,
            ::com::rdk::hal::planecontrol::Property::VISIBLE, propertyValue, aidl_return);
    }
    GraphicsPlaneVisibleGuard(const GraphicsPlaneVisibleGuard&) = delete;
    GraphicsPlaneVisibleGuard& operator=(const GraphicsPlaneVisibleGuard&) = delete;

private:
    int32_t mPlaneIndex;
};

static const planeControl_Cap* findPlaneProfile(int32_t planeIndex)
{
    for (const auto& cap : gPlaneControl_hfp)
    {
        if (cap.planeIndex == planeIndex)
        {
            return &cap;
        }
    }
    return nullptr;
}

/* Advertised capabilities of the plane with the given index; false if the plane is not advertised */
static bool getPlaneCapability(int32_t planeIndex, ::com::rdk::hal::planecontrol::PlaneCapabilities& planeCapability)
{
    std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> capabilities;
    PLANE_CONTROL_GET_CAPABILITIES(capabilities);
    const auto capability = std::find_if(capabilities.begin(), capabilities.end(),
        [planeIndex](const auto& entry) { return entry.planeIndex == planeIndex; });
    if (capability == capabilities.end())
    {
        return false;
    }
    planeCapability = *capability;
    return true;
}

/* Sets position and size of a plane in one call; false if the HAL does not accept it */
static bool setPlaneGeometry(int32_t planeIndex, int32_t x, int32_t y, int32_t width, int32_t height)
{
    using Property = ::com::rdk::hal::planecontrol::Property;
    std::vector<::com::rdk::hal::planecontrol::PropertyKVPair> properties;
    PLANE_CONTROL_ADD_PROP_TO_LIST(properties, Property::X, x);
    PLANE_CONTROL_ADD_PROP_TO_LIST(properties, Property::Y, y);
    PLANE_CONTROL_ADD_PROP_TO_LIST(properties, Property::WIDTH, width);
    PLANE_CONTROL_ADD_PROP_TO_LIST(properties, Property::HEIGHT, height);
    bool accepted = false;
    return gPlaneControlservice->setPropertyMultiAtomic(planeIndex, properties, &accepted).isOk() && accepted;
}

// ---------------------------------------------------------------------------
// checkPlaneMappings
// ---------------------------------------------------------------------------

void checkPlaneMappings(vector<::com::rdk::hal::planecontrol::SourcePlaneMapping> expectedMapping)
{
    std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> capabilities;
    PLANE_CONTROL_GET_CAPABILITIES(capabilities);
    const auto videoPlaneCount = std::count_if(
        capabilities.begin(), capabilities.end(), [](const auto& capability) {
            return capability.type == ::com::rdk::hal::planecontrol::PlaneType::VIDEO;
        });

    std::vector<SourcePlaneMapping> retrievedMappings;
    UT_LOG_INFO("Calling getVideoSourceDestinationPlaneMapping(OUT:retrievedMappings[])");
    auto status = gPlaneControlservice->getVideoSourceDestinationPlaneMapping(&retrievedMappings);
    UT_LOG_INFO("Result getVideoSourceDestinationPlaneMapping(OUT:retrievedMappings[], status:[isOK:%s, exception:%s])",
                UT_Control_GetMapString(bool_mapTable, status.isOk()),
                UT_Control_GetMapString(statusException_mapTable, status.exceptionCode()));
    UT_ASSERT_TRUE(status.isOk());
    UT_ASSERT_EQUAL(retrievedMappings.size(), static_cast<size_t>(videoPlaneCount));
    for (const auto& capability : capabilities)
    {
        if (capability.type != ::com::rdk::hal::planecontrol::PlaneType::VIDEO)
        {
            continue;
        }

        const auto mappingCount = std::count_if(
            retrievedMappings.begin(), retrievedMappings.end(),
            [&capability](const auto& mapping) {
                return mapping.destinationPlaneIndex == capability.planeIndex;
            });
        UT_ASSERT_EQUAL(mappingCount, 1)
            << "Expected exactly one mapping for VIDEO plane " << capability.planeIndex;
    }

    for (const auto& expected : expectedMapping)
    {
        const auto actual = std::find_if(
            retrievedMappings.begin(), retrievedMappings.end(),
            [&expected](const auto& mapping) {
                return mapping.destinationPlaneIndex == expected.destinationPlaneIndex;
            });
        UT_ASSERT_NOT_EQUAL(actual, retrievedMappings.end())
            << "No mapping returned for VIDEO plane " << expected.destinationPlaneIndex;
        if (actual == retrievedMappings.end())
        {
            continue;
        }
        UT_ASSERT_EQUAL(expected.sourceType, actual->sourceType);
        UT_ASSERT_EQUAL(expected.sourceIndex, actual->sourceIndex);
    }
}

// ---------------------------------------------------------------------------
// PlaneControlTest constructor
// ---------------------------------------------------------------------------

PlaneControlTest::PlaneControlTest(
    planeControlTestConfig_t planeConfig,
    const std::vector<PlaneControlHDMIInputEntry>& hdmiInputList,
    const std::vector<PlaneControlCompositeInputEntry>& compositeInputList,
    const std::vector<PlaneControlHDMIOutputEntry>& hdmiOutputList)
    : mPlaneConfig(std::move(planeConfig)),
      mHDMIInputList(hdmiInputList),
      mCompositeInputList(compositeInputList),
      mHDMIOutputList(hdmiOutputList)
{
    std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> capabilities;
    std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> videoCapabilities;
    videoPlaneIndex.clear();
    graphicsPlaneIndex.clear();
    PLANE_CONTROL_GET_CAPABILITIES(capabilities);
    for (const auto& plane : capabilities)
    {
        if (plane.type == com::rdk::hal::planecontrol::PlaneType::VIDEO)
        {
            videoPlaneIndex.push_back(plane.planeIndex);
            videoCapabilities.push_back(plane);
        }
        if (plane.type == com::rdk::hal::planecontrol::PlaneType::GRAPHICS)
            graphicsPlaneIndex.push_back(plane.planeIndex);
    }

    if (!isGraphicsPlaneTestName(mPlaneConfig.testName))
    {
        if (mPlaneConfig.planeMappings.size() > videoCapabilities.size())
        {
            const std::string errorMessage =
                "Test requests " + std::to_string(mPlaneConfig.planeMappings.size()) +
                " mappings but only " + std::to_string(videoCapabilities.size()) +
                " VIDEO planes are advertised";
            throw std::runtime_error(errorMessage);
        }

        for (size_t mappingIndex = 0; mappingIndex < mPlaneConfig.planeMappings.size(); ++mappingIndex)
        {
            const auto& configuredMapping = mPlaneConfig.planeMappings[mappingIndex];
            if (configuredMapping.destinationPlaneIndex < 0 ||
                static_cast<size_t>(configuredMapping.destinationPlaneIndex) >=
                    videoCapabilities.size())
            {
                throw std::runtime_error(
                    "Configured VIDEO plane slot " +
                    std::to_string(configuredMapping.destinationPlaneIndex) +
                    " is unavailable; platform advertises " +
                    std::to_string(videoCapabilities.size()) + " VIDEO plane(s)");
            }

            const auto& capability =
                videoCapabilities[configuredMapping.destinationPlaneIndex];
            const auto& sourceTypes = capability.sourceTypes;
            const bool sourceSupported = std::find(sourceTypes.begin(), sourceTypes.end(),
                                                   configuredMapping.sourceType) != sourceTypes.end();
            if (!sourceSupported)
            {
                const std::string errorMessage =
                    "VIDEO plane " + std::to_string(capability.planeIndex) +
                    " does not support configured source type " +
                    std::to_string(static_cast<int>(configuredMapping.sourceType));
                throw std::runtime_error(errorMessage);
            }

            mPlaneConfig.planeMappings[mappingIndex].destinationPlaneIndex = capability.planeIndex;
            UT_LOG_INFO("Using advertised VIDEO planeIndex=%d for mapping %zu",
                        capability.planeIndex, mappingIndex);
        }
    }
}

PlaneControlTest::~PlaneControlTest()
{
    stopInputSources();
    stopOutputPaths();
}

void PlaneControlTest::startInputSources()
{
    for (const auto& mapping : mPlaneConfig.planeMappings)
    {
        if (mapping.sourceType == ::com::rdk::hal::planecontrol::SourceType::HDMI)
        {
            if (std::find(mStartedHDMIInputs.begin(), mStartedHDMIInputs.end(),
                          mapping.sourceIndex) != mStartedHDMIInputs.end())
            {
                continue;
            }

            if (startHdmiInputPath(mapping.sourceIndex))
            {
                mStartedHDMIInputs.push_back(mapping.sourceIndex);
            }
        }
        else if (mapping.sourceType == ::com::rdk::hal::planecontrol::SourceType::COMPOSITE)
        {
            if (std::find(mStartedCompositeInputs.begin(), mStartedCompositeInputs.end(),
                          mapping.sourceIndex) != mStartedCompositeInputs.end())
            {
                continue;
            }

            if (startCompositeInputPath(mapping.sourceIndex))
            {
                mStartedCompositeInputs.push_back(mapping.sourceIndex);
            }
        }
    }
}

void PlaneControlTest::stopInputSources()
{
    for (const auto sourceIndex : mStartedHDMIInputs)
    {
        stopHdmiInputPath(sourceIndex);
    }
    mStartedHDMIInputs.clear();

    for (const auto sourceIndex : mStartedCompositeInputs)
    {
        stopCompositeInputPath(sourceIndex);
    }
    mStartedCompositeInputs.clear();
}

// ---------------------------------------------------------------------------
// PlaneControlTest::run
// ---------------------------------------------------------------------------

/* Swapping maps the video again, and a newly mapped plane shows only frames that are still queued: it needs a
 * running video. Vsync asks no question. */
bool PlaneControlTest::pausesOnLastFrame(const std::string& testName)
{
    return !isGraphicsPlaneTestName(testName) &&
           testName != "Planecontrol_Swapping" &&
           testName != "Planecontrol_Vsync";
}

void PlaneControlTest::run()
{
    if (isGraphicsPlaneTestName(mPlaneConfig.testName) && graphicsPlaneIndex.empty())
    {
        UT_LOG_INFO("Skipping %s because no GRAPHICS plane is advertised by the platform HFP/capabilities",
                    mPlaneConfig.testName.c_str());
        return;
    }

    if (mPlaneConfig.testName == "Planecontrol_Swapping" &&
        mPlaneConfig.planeMappings.size() >= 2)
    {
        std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> capabilities;
        PLANE_CONTROL_GET_CAPABILITIES(capabilities);
        for (size_t mappingIndex = 0;
             mappingIndex < mPlaneConfig.planeMappings.size();
             ++mappingIndex)
        {
            const auto& destination = mPlaneConfig.planeMappings[mappingIndex];
            const auto& rotatedSource = mPlaneConfig.planeMappings[
                (mappingIndex + 1) % mPlaneConfig.planeMappings.size()];
            const auto capability = std::find_if(
                capabilities.begin(), capabilities.end(),
                [&destination](const auto& candidate) {
                    return candidate.type == ::com::rdk::hal::planecontrol::PlaneType::VIDEO &&
                           candidate.planeIndex == destination.destinationPlaneIndex;
                });
            UT_ASSERT_NOT_EQUAL(capability, capabilities.end())
                << "No VIDEO capability found for plane "
                << destination.destinationPlaneIndex;
            if (capability == capabilities.end())
            {
                return;
            }

            if (std::find(capability->sourceTypes.begin(),
                          capability->sourceTypes.end(),
                          rotatedSource.sourceType) == capability->sourceTypes.end())
            {
                UT_LOG_INFO(
                    "Skipping Planecontrol_Swapping: VIDEO plane %d does not support rotated source type %d",
                    destination.destinationPlaneIndex,
                    static_cast<int>(rotatedSource.sourceType));
                GTEST_SKIP() << "A rotated source type is unsupported by its destination VIDEO plane";
                return;
            }
        }
    }

    startOutputPaths();
    startInputSources();

    bool aidl_return = false;
    const bool skipPreMapping = isGraphicsPlaneTestName(mPlaneConfig.testName);
    if (!skipPreMapping)
    {
        UT_ASSERT_TRUE(!mPlaneConfig.planeMappings.empty())
            << "Test requires at least one source-to-destination mapping: "
            << mPlaneConfig.testName;
        UT_LOG_INFO("Applying %zu source-to-destination plane mapping(s) for %s",
                    mPlaneConfig.planeMappings.size(), mPlaneConfig.testName.c_str());
        for (const auto& mapping : mPlaneConfig.planeMappings)
        {
            UT_LOG_INFO("SourcePlaneMapping: sourceType=%d, sourceIndex=%d, destinationPlaneIndex=%d",
                        static_cast<int>(mapping.sourceType), mapping.sourceIndex,
                        mapping.destinationPlaneIndex);
        }
        PLANE_CONTROL_SET_VIDEO_SOURCE_MAPPING_POS(mPlaneConfig.planeMappings, aidl_return);
        checkPlaneMappings(mPlaneConfig.planeMappings);

        /* rdk-halif-aidl 0.23.0: the video sink reports first frame rendered once its plane is mapped */
        const bool mapsVideoSink = std::any_of(
            mPlaneConfig.planeMappings.begin(), mPlaneConfig.planeMappings.end(),
            [](const auto& mapping) {
                return mapping.sourceType == ::com::rdk::hal::planecontrol::SourceType::VIDEO_SINK;
            });
        if (mapsVideoSink && mWaitForFirstFrameRendered)
        {
            if (!mWaitForFirstFrameRendered())
            {
                UT_ASSERT_TRUE(false) << "First frame rendered not received after mapping the video plane: "
                                      << mPlaneConfig.testName;
                return;
            }
            UT_LOG_INFO("First frame rendered after plane mapping; applying %s properties",
                        mPlaneConfig.testName.c_str());
        }

        for (const auto& mapping : mPlaneConfig.planeMappings)
        {
            setAndVerifyIntProperty(
                mapping.destinationPlaneIndex,
                ::com::rdk::hal::planecontrol::Property::VISIBLE, 1);
        }

        /* From here the tests change the plane and ask the user about the picture, so it must stay on the screen */
        if (mWaitForPausedPicture && !mWaitForPausedPicture())
        {
            UT_ASSERT_TRUE(false) << "The video was not paused on its last frame: " << mPlaneConfig.testName;
            return;
        }
        if (mPlaneConfig.testName == "Planecontrol_Mapping")
        {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
            char prompt[256];
            snprintf(prompt, sizeof(prompt),
                     "Validate %s: Is the mapped source visible on plane %d?",
                     mPlaneConfig.testName.c_str(),
                     mPlaneConfig.planeMappings.front().destinationPlaneIndex);
            UT_ASSERT_TRUE(askUserYesNo(prompt));
        }
        if (mPlaneConfig.testName != "Planecontrol_Mapping" &&
            mPlaneConfig.testName != "Planecontrol_Alpha")
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
        }
    }
    if (mPlaneConfig.testName == "Planecontrol_Swapping")
    {
        // Swap planes
        aidl_return = false;
        if (mPlaneConfig.planeMappings.size() >= 2)
        {
            auto unmapMappings = mPlaneConfig.planeMappings;
            for (auto& mapping : unmapMappings)
            {
                mapping.destinationPlaneIndex = -1;
            }
            PLANE_CONTROL_SET_VIDEO_SOURCE_MAPPING_POS(unmapMappings, aidl_return);

            const auto firstSourceType = mPlaneConfig.planeMappings.front().sourceType;
            const auto firstSourceIndex = mPlaneConfig.planeMappings.front().sourceIndex;
            for (size_t i = 0; i < mPlaneConfig.planeMappings.size() - 1; i++)
            {
                mPlaneConfig.planeMappings[i].sourceType =
                    mPlaneConfig.planeMappings[i + 1].sourceType;
                mPlaneConfig.planeMappings[i].sourceIndex =
                    mPlaneConfig.planeMappings[i + 1].sourceIndex;
            }
            mPlaneConfig.planeMappings.back().sourceType = firstSourceType;
            mPlaneConfig.planeMappings.back().sourceIndex = firstSourceIndex;
        }
        PLANE_CONTROL_SET_VIDEO_SOURCE_MAPPING_POS(mPlaneConfig.planeMappings, aidl_return);
        checkPlaneMappings(mPlaneConfig.planeMappings);
        std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
        char prompt[256];
        snprintf(prompt, sizeof(prompt),
                 "Validate %s: Did the planes get swapped ?",
                 mPlaneConfig.testName.c_str());
        bool result = askUserYesNo(prompt);
        UT_ASSERT_TRUE(result);
    }
    // Aspect Ratio
    if (mPlaneConfig.testName == "Planecontrol_Aspectratio")
    {
        UT_ASSERT_TRUE(!mPlaneConfig.aspectRatios.empty())
            << "Planecontrol_Aspectratio requires Inputs.aspectRatios";
        aidl_return = false;
        for (const auto& map : mPlaneConfig.planeMappings)
        {
            for (const auto& aspectRatio : mPlaneConfig.aspectRatios)
            {
                const char* aspectRatioName = "UNKNOWN";
                switch (aspectRatio)
                {
                case ::com::rdk::hal::planecontrol::AspectRatio::ZOOM_WITH_ASPECT:
                    aspectRatioName = "ZOOM_WITH_ASPECT";
                    break;
                case ::com::rdk::hal::planecontrol::AspectRatio::FULL_STRETCH:
                    aspectRatioName = "FULL_STRETCH";
                    break;
                case ::com::rdk::hal::planecontrol::AspectRatio::FULL_WITH_ASPECT:
                    aspectRatioName = "FULL_WITH_ASPECT";
                    break;
                }
                ::com::rdk::hal::PropertyValue propertyValue;
                propertyValue.value = ::com::rdk::hal::PropertyValue::Value::make<
                    ::com::rdk::hal::PropertyValue::Value::intValue>(
                    static_cast<uint32_t>(aspectRatio));
                PLANE_CONTROL_SET_PROPERTY_POS(map.destinationPlaneIndex,
                    ::com::rdk::hal::planecontrol::Property::ASPECT_RATIO, propertyValue, aidl_return);
                std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
                char prompt[256];
                snprintf(prompt, sizeof(prompt),
                         "Validate %s: is %s displayed correctly?",
                         mPlaneConfig.testName.c_str(), aspectRatioName);
                bool result = askUserYesNo(prompt);
                UT_ASSERT_TRUE(result);
            }
        }
    }
    // Z Order
    if (mPlaneConfig.testName == "Planecontrol_Zorder")
    {
        aidl_return = false;
        for (const auto& map : mPlaneConfig.planeMappings)
        {
            const planeControl_Cap* cap = findPlaneProfile(map.destinationPlaneIndex);
            if (cap == nullptr || !cap->supportsZOrder)
            {
                UT_LOG_INFO("Skipping ZORDER for plane %d: supportsZOrder is false",
                            map.destinationPlaneIndex);
                GTEST_SKIP() << "Skipping ZORDER for plane " << map.destinationPlaneIndex << ": supportsZOrder is false";
                continue;
            }

            ::com::rdk::hal::PropertyValue propertyValue;
            for (uint32_t zorder = 0; zorder < mPlaneConfig.planeMappings.size(); zorder++)
            {
                propertyValue.value = ::com::rdk::hal::PropertyValue::Value::make<
                    ::com::rdk::hal::PropertyValue::Value::intValue>(zorder);
                PLANE_CONTROL_SET_PROPERTY_POS(map.destinationPlaneIndex,
                    ::com::rdk::hal::planecontrol::Property::ZORDER, propertyValue, aidl_return);
                std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
                char prompt[256];
                snprintf(prompt, sizeof(prompt),
                         "Validate %s: did Zorder of the plane changed?",
                         mPlaneConfig.testName.c_str());
                bool result = askUserYesNo(prompt);
                UT_ASSERT_TRUE(result);
            }
            propertyValue.value = ::com::rdk::hal::PropertyValue::Value::make<
                ::com::rdk::hal::PropertyValue::Value::intValue>(0);
            PLANE_CONTROL_SET_PROPERTY_POS(map.destinationPlaneIndex,
                ::com::rdk::hal::planecontrol::Property::ZORDER, propertyValue, aidl_return);
        }
    }
    // Visibility
    if (mPlaneConfig.testName == "Planecontrol_Visibility")
    {
        aidl_return = false;
        for (const auto& map : mPlaneConfig.planeMappings)
        {
            for (uint32_t visibility = 0; visibility < 2; visibility++)
            {
                setAndVerifyIntProperty(
                    map.destinationPlaneIndex,
                    ::com::rdk::hal::planecontrol::Property::VISIBLE, visibility);
                std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
                char prompt[256];
                snprintf(prompt, sizeof(prompt),
                         "Validate %s: Is plane %d visible now?",
                         mPlaneConfig.testName.c_str(), map.destinationPlaneIndex);
                bool result = askUserYesNo(prompt);
                UT_ASSERT_EQUAL(result, (bool)visibility);
            }
        }
    }
    // Overscan
    if (mPlaneConfig.testName == "Planecontrol_Overscan")
    {
        aidl_return = false;
        for (const auto& map : mPlaneConfig.planeMappings)
        {
            ::com::rdk::hal::PropertyValue propertyValue;
            for (uint32_t overscan = 0; overscan <= 100; overscan += 10)
            {
                propertyValue.value = ::com::rdk::hal::PropertyValue::Value::make<
                    ::com::rdk::hal::PropertyValue::Value::intValue>(overscan);
                PLANE_CONTROL_SET_PROPERTY_POS(map.destinationPlaneIndex,
                    ::com::rdk::hal::planecontrol::Property::OVERSCAN, propertyValue, aidl_return);
                std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
                char prompt[256];
                if (overscan == 0)
                {
                    snprintf(prompt, sizeof(prompt),
                             "Validate %s: overscan is 0%%. Is the full image visible?",
                             mPlaneConfig.testName.c_str());
                }
                else
                {
                    snprintf(prompt, sizeof(prompt),
                             "Validate %s: overscan is now %u%%. Did the plane overscan change?",
                             mPlaneConfig.testName.c_str(), overscan);
                }
                bool result = askUserYesNo(prompt);
                UT_ASSERT_TRUE(result);
            }
            propertyValue.value = ::com::rdk::hal::PropertyValue::Value::make<
                ::com::rdk::hal::PropertyValue::Value::intValue>(0);
            PLANE_CONTROL_SET_PROPERTY_POS(map.destinationPlaneIndex,
                ::com::rdk::hal::planecontrol::Property::OVERSCAN, propertyValue, aidl_return);
            /* Show the normal picture again before the video ends */
            std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
        }
    }
    // Alpha (a step where no plane supports alpha is skipped before the playback, see runSingleProcessTest())
    if (mPlaneConfig.testName == "Planecontrol_Alpha")
    {
        aidl_return = false;
        for (size_t i = 0; i < mPlaneConfig.planeMappings.size(); ++i)
        {
            const int32_t videoPlane = mPlaneConfig.planeMappings[i].destinationPlaneIndex;
            ::com::rdk::hal::planecontrol::PlaneCapabilities videoCap;
            if (!getPlaneCapability(videoPlane, videoCap))
            {
                UT_ASSERT_TRUE(false) << "No capabilities for video plane " << videoPlane;
                continue;
            }
            if (!videoCap.supportsAlpha)
            {
                UT_LOG_INFO("Skipping ALPHA for plane %d: supportsAlpha is false", videoPlane);
                continue;
            }

            /* Default geometry (Property.aidl) unless the test configuration sets it */
            int32_t videoX = 0;
            int32_t videoY = 0;
            int32_t videoWidth = videoCap.maxWidth;
            int32_t videoHeight = videoCap.maxHeight;
            if (i < mPlaneConfig.size.size())
            {
                videoHeight = static_cast<int32_t>(mPlaneConfig.size[i].first);
                videoWidth = static_cast<int32_t>(mPlaneConfig.size[i].second);
            }
            if (i < mPlaneConfig.positions.size())
            {
                videoX = static_cast<int32_t>(mPlaneConfig.positions[i].first);
                videoY = static_cast<int32_t>(mPlaneConfig.positions[i].second);
            }
            UT_ASSERT_TRUE(setPlaneGeometry(videoPlane, videoX, videoY, videoWidth, videoHeight))
                << "Failed to set video plane " << videoPlane << " to X=" << videoX << ", Y=" << videoY << ", "
                << videoWidth << "x" << videoHeight;

            /* run() made every mapped plane visible: hide the others during this check, so only black is behind the
             * video and nothing covers it */
            const auto setOtherPlanesVisible = [&](int32_t visible)
            {
                for (const auto& other : mPlaneConfig.planeMappings)
                {
                    if (other.destinationPlaneIndex != videoPlane)
                    {
                        setAndVerifyIntProperty(other.destinationPlaneIndex,
                            ::com::rdk::hal::planecontrol::Property::VISIBLE, visible);
                    }
                }
            };
            setOtherPlanesVisible(0);

            /* Small blue box in the centre of the video, as a fixed reference while the video fades in from black.
             * The graphics plane is above the video by default, so it is resized to the box and does not cover the
             * video. It is only a visual aid: the test continues if it cannot be shown. */
            PlaneControlGraphicsController graphics;
            PlaneControlGraphicsController::GraphicsFbClientBuffer boxBuffer;
            ::com::rdk::hal::planecontrol::PlaneCapabilities graphicsCap;
            const int32_t graphicsPlane = graphicsPlaneIndex.empty() ? -1 : graphicsPlaneIndex.front();
            const bool hasGraphics = graphicsPlane >= 0 && getPlaneCapability(graphicsPlane, graphicsCap) &&
                                     videoCap.frameWidth > 0 && videoCap.frameHeight > 0;
            bool boxShown = false;
            if (hasGraphics)
            {
                /* A quarter of the video size, converted to the graphics plane reference frame */
                const int32_t boxWidth = videoWidth * graphicsCap.frameWidth / videoCap.frameWidth / 4;
                const int32_t boxHeight = videoHeight * graphicsCap.frameHeight / videoCap.frameHeight / 4;
                const int32_t boxX = videoX * graphicsCap.frameWidth / videoCap.frameWidth + boxWidth * 3 / 2;
                const int32_t boxY = videoY * graphicsCap.frameHeight / videoCap.frameHeight + boxHeight * 3 / 2;
                boxShown = setPlaneGeometry(graphicsPlane, boxX, boxY, boxWidth, boxHeight) &&
                           graphics.connectPlaneControlProvider(graphicsPlane) &&
                           graphics.createAndCommitSolidColorBuffer(boxWidth, boxHeight, 0, 160, 255, boxBuffer);
            }
            if (hasGraphics)
            {
                /* Without the box the graphics plane is hidden, so it cannot cover the video */
                setAndVerifyIntProperty(graphicsPlane, ::com::rdk::hal::planecontrol::Property::VISIBLE, boxShown ? 1 : 0);
            }
            if (!boxShown)
            {
                UT_LOG_WARNING("Blue reference box not shown, continuing without it");
            }

            for (const int32_t alpha : {0, 64, 128, 192, 255})
            {
                ::com::rdk::hal::PropertyValue alphaValue;
                alphaValue.value = ::com::rdk::hal::PropertyValue::Value::make<
                    ::com::rdk::hal::PropertyValue::Value::intValue>(alpha);
                PLANE_CONTROL_SET_PROPERTY_POS(videoPlane,
                    ::com::rdk::hal::planecontrol::Property::ALPHA, alphaValue, aidl_return);
                std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
                char prompt[256];
                snprintf(prompt, sizeof(prompt),
                         "Validate %s: alpha is %d. Is the video about %d%% visible over black%s?",
                         mPlaneConfig.testName.c_str(), alpha, (alpha * 100 + 127) / 255,
                         boxShown ? ", with a solid blue box in its centre" : "");
                UT_ASSERT_TRUE(askUserYesNo(prompt));
            }

            if (hasGraphics)
            {
                /* Show a transparent frame before destroying the box, for a HAL that keeps the last frame on the
                 * screen. If that is not possible, VISIBLE=0 hides the plane. */
                PlaneControlGraphicsController::GraphicsFbClientBuffer clearBuffer;
                if (boxShown && graphics.getMaxGraphicsFrameBuffers() >= 2 &&
                    graphics.createGraphicsFbBuffer(boxBuffer.width, boxBuffer.height, clearBuffer))
                {
                    graphics.commitTransparentBuffer(clearBuffer);
                }
                setAndVerifyIntProperty(graphicsPlane, ::com::rdk::hal::planecontrol::Property::VISIBLE, 0);
                bool cleaned = graphics.destroyGraphicsFbBuffer(clearBuffer);
                cleaned = graphics.destroyGraphicsFbBuffer(boxBuffer) && cleaned;
                /* Back to the default geometry (Property.aidl) */
                cleaned = setPlaneGeometry(graphicsPlane, 0, 0, graphicsCap.maxWidth, graphicsCap.maxHeight) && cleaned;
                if (!cleaned)
                {
                    UT_LOG_WARNING("Graphics plane %d was not fully cleaned up after the Alpha test", graphicsPlane);
                }
            }
            setOtherPlanesVisible(1);
        }
    }
    // Dynamic Range
    if (mPlaneConfig.testName == "Planecontrol_Dynamicrange")
    {
        char prompt[256];
        snprintf(prompt, sizeof(prompt),
                 "Validate %s: is plane displaying video properly ?",
                 mPlaneConfig.testName.c_str());
        bool result = askUserYesNo(prompt);
        UT_ASSERT_TRUE(result);
        // play different stream with dynamic range in test config.
    }
    // Pixel Format
    if (mPlaneConfig.testName == "Planecontrol_Pixelformat")
    {
        char prompt[256];
        snprintf(prompt, sizeof(prompt),
                 "Validate %s: is plane displaying video properly ?",
                 mPlaneConfig.testName.c_str());
        bool result = askUserYesNo(prompt);
        UT_ASSERT_TRUE(result);
        // play different stream with different resolution in test config.
    }
    // Position
    if (mPlaneConfig.testName == "Planecontrol_Position")
    {
        aidl_return = false;
        for (size_t i = 0; i < mPlaneConfig.planeMappings.size(); i++)
        {
            ::com::rdk::hal::planecontrol::SourcePlaneMapping map = mPlaneConfig.planeMappings[i];
            if (i >= mPlaneConfig.positions.size())
            {
                continue;
            }
            std::pair<uint32_t, uint32_t> position = mPlaneConfig.positions[i];
            /* X and Y are coordinates inside the plane's frame (PlaneCapabilities.frameWidth / frameHeight) */
            ::com::rdk::hal::planecontrol::PlaneCapabilities planeCapability;
            if (getPlaneCapability(map.destinationPlaneIndex, planeCapability) &&
                (position.first >= static_cast<uint32_t>(planeCapability.frameWidth) ||
                 position.second >= static_cast<uint32_t>(planeCapability.frameHeight)))
            {
                UT_LOG_WARNING("Skipping position X=%u, Y=%u for planeIndex=%d: outside its frame %dx%d",
                               position.first, position.second, map.destinationPlaneIndex,
                               planeCapability.frameWidth, planeCapability.frameHeight);
                continue;
            }
            std::vector<::com::rdk::hal::planecontrol::PropertyKVPair> propertyKVList;
            PLANE_CONTROL_ADD_PROP_TO_LIST(propertyKVList, ::com::rdk::hal::planecontrol::Property::X, position.first);
            PLANE_CONTROL_ADD_PROP_TO_LIST(propertyKVList, ::com::rdk::hal::planecontrol::Property::Y, position.second);
            PLANE_CONTROL_SET_PROPERTY_MULTI_ATOMIC(map.destinationPlaneIndex, propertyKVList);
            std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
            char prompt[256];
            snprintf(prompt, sizeof(prompt),
                     "Validate %s: did plane position change ?",
                     mPlaneConfig.testName.c_str());
            bool result = askUserYesNo(prompt);
            UT_ASSERT_TRUE(result);
        }
    }
    // Size
    if (mPlaneConfig.testName == "Planecontrol_WindowSize")
    {
        aidl_return = false;
        UT_ASSERT_TRUE(!mPlaneConfig.planeMappings.empty())
            << "Planecontrol_WindowSize requires a mapped VIDEO plane";
        if (mPlaneConfig.planeMappings.empty())
        {
            return;
        }

        const auto& map = mPlaneConfig.planeMappings.front();
        ::com::rdk::hal::planecontrol::PlaneCapabilities planeCapability;
        const bool hasCapability = getPlaneCapability(map.destinationPlaneIndex, planeCapability);
        size_t sizesExercised = 0;
        for (const auto& size : mPlaneConfig.size)
        {
            /* The plane can be set only up to its advertised size (PlaneCapabilities.maxWidth / maxHeight) */
            if (hasCapability && (size.first > static_cast<uint32_t>(planeCapability.maxHeight) ||
                                  size.second > static_cast<uint32_t>(planeCapability.maxWidth)))
            {
                UT_LOG_WARNING("Skipping size %ux%u for planeIndex=%d: above its maximum %dx%d",
                               size.second, size.first, map.destinationPlaneIndex,
                               planeCapability.maxWidth, planeCapability.maxHeight);
                continue;
            }
            ++sizesExercised;
            ::com::rdk::hal::PropertyValue propertyValue;
            propertyValue.value = ::com::rdk::hal::PropertyValue::Value::make<
                ::com::rdk::hal::PropertyValue::Value::intValue>(size.first);
            PLANE_CONTROL_SET_PROPERTY_POS(map.destinationPlaneIndex,
                ::com::rdk::hal::planecontrol::Property::HEIGHT, propertyValue, aidl_return);
            propertyValue.value = ::com::rdk::hal::PropertyValue::Value::make<
                ::com::rdk::hal::PropertyValue::Value::intValue>(size.second);
            PLANE_CONTROL_SET_PROPERTY_POS(map.destinationPlaneIndex,
                ::com::rdk::hal::planecontrol::Property::WIDTH, propertyValue, aidl_return);
            std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
            char prompt[256];
            snprintf(prompt, sizeof(prompt),
                     "Validate %s: plane size is now %ux%u. Did the plane size change?",
                     mPlaneConfig.testName.c_str(), size.second, size.first);
            bool result = askUserYesNo(prompt);
            UT_LOG_INFO("WindowSize validation completed for planeIndex=%d: result=%s",
                        map.destinationPlaneIndex, result ? "yes" : "no");
            UT_ASSERT_TRUE(result);
        }
        if (sizesExercised == 0)
        {
            UT_IGNORE_TEST() << "No configured window size is supported by planeIndex=" << map.destinationPlaneIndex;
            return;
        }
    }
    // Graphics plane tests (Client and Auto modes)
    if (isGraphicsPlaneTestName(mPlaneConfig.testName))
    {
        const bool clientMode = isGraphicsPlaneClientTest(mPlaneConfig.testName);
        UT_ASSERT_TRUE(!graphicsPlaneIndex.empty()) << "No GRAPHICS plane found for " << mPlaneConfig.testName;

        for (const auto& index : graphicsPlaneIndex)
        {
            GraphicsPlaneVisibleGuard graphicsVisibleGuard(index);
            setAndVerifyIntProperty(
                index, ::com::rdk::hal::planecontrol::Property::VISIBLE, 1);
            if (clientMode)
            {
                const GraphicsClientPattern clientPattern = getGraphicsClientPattern();
                PlaneControlGraphicsController graphicsClient;
                const bool connected = graphicsClient.connectPlaneControlProvider(index);
                UT_ASSERT_TRUE(connected) << "connectPlaneControlProvider failed for plane: " << index;

                PlaneControlGraphicsController::GraphicsFbClientBuffer fb1;
                PlaneControlGraphicsController::GraphicsFbClientBuffer fb2;
                UT_ASSERT_TRUE(graphicsClient.createGraphicsFbBuffer(1920, 1080, fb1))
                    << "createGraphicsFbBuffer FB1 failed for plane: " << index;
                UT_ASSERT_TRUE(graphicsClient.createGraphicsFbBuffer(1920, 1080, fb2))
                    << "createGraphicsFbBuffer FB2 failed for plane: " << index;
                UT_ASSERT_NOT_EQUAL(fb1.graphicsFbId, fb2.graphicsFbId)
                    << "Client buffers must have unique graphicsFbId for plane: " << index;

                const size_t mapLen1 = static_cast<size_t>(fb1.offset) +
                                       static_cast<size_t>(fb1.stride) * static_cast<size_t>(fb1.height);
                void* map1 = mmap(nullptr, mapLen1, PROT_READ | PROT_WRITE, MAP_SHARED, fb1.fd, 0);
                if (map1 != MAP_FAILED)
                {
                    drawClientPatternToDmaBuf(clientPattern,
                                              static_cast<uint8_t*>(map1),
                                              fb1.stride, fb1.width, fb1.height, fb1.offset,
                                              255, 165, 0);
                    munmap(map1, mapLen1);
                }

                const size_t mapLen2 = static_cast<size_t>(fb2.offset) +
                                       static_cast<size_t>(fb2.stride) * static_cast<size_t>(fb2.height);
                void* map2 = mmap(nullptr, mapLen2, PROT_READ | PROT_WRITE, MAP_SHARED, fb2.fd, 0);
                if (map2 != MAP_FAILED)
                {
                    drawClientPatternToDmaBuf(clientPattern,
                                              static_cast<uint8_t*>(map2),
                                              fb2.stride, fb2.width, fb2.height, fb2.offset,
                                              0, 255, 255);
                    munmap(map2, mapLen2);
                }

                const int32_t pairCount = 4;
                for (int32_t pair = 0; pair < pairCount; ++pair)
                {
                    auto& firstFb  = (pair % 2 == 0) ? fb1 : fb2;
                    auto& secondFb = (pair % 2 == 0) ? fb2 : fb1;

                    bool accepted = false;
                    UT_ASSERT_TRUE(graphicsClient.commitGraphicsFbBuffer(firstFb.graphicsFbId, accepted));
                    UT_ASSERT_TRUE(accepted) << "commitGraphicsFbBuffer first failed for plane: " << index;
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));

                    for (;;)
                    {
                        int32_t tmpReleasedId  = -1;
                        int64_t tmpElapsedNs   = -1;
                        if (!graphicsClient.waitForReleasedGraphicsFb(tmpReleasedId, tmpElapsedNs, 0))
                        {
                            break;
                        }
                    }

                    accepted = false;
                    UT_ASSERT_TRUE(graphicsClient.commitGraphicsFbBuffer(secondFb.graphicsFbId, accepted));
                    UT_ASSERT_TRUE(accepted) << "commitGraphicsFbBuffer second failed for plane: " << index;

                    int32_t releasedId  = -1;
                    int64_t elapsedNs   = -1;
                    UT_ASSERT_TRUE(graphicsClient.waitForReleasedGraphicsFb(releasedId, elapsedNs))
                        << "waitForReleasedGraphicsFb failed for plane: " << index << " pair=" << pair;
                    if (pair == 0)
                    {
                        UT_ASSERT_TRUE(releasedId == -1 || releasedId == firstFb.graphicsFbId)
                            << "Unexpected released buffer id for plane: " << index;
                    }
                    else
                    {
                        UT_ASSERT_EQUAL(releasedId, firstFb.graphicsFbId)
                            << "Unexpected released buffer id for plane: " << index << " pair=" << pair;
                    }
                    UT_ASSERT_TRUE(elapsedNs >= 0) << "Invalid elapsedNs for plane: " << index;
                }

                std::vector<GraphicsClientPattern> interactivePatterns = {
                    GraphicsClientPattern::TRIANGLE,
                    GraphicsClientPattern::RECTANGLE,
                    GraphicsClientPattern::SOLID_YELLOW
                };
                if (hasGraphicsClientImagePath())
                {
                    interactivePatterns.push_back(GraphicsClientPattern::IMAGE);
                }

                for (const auto patternToShow : interactivePatterns)
                {
                    const size_t redrawLen = static_cast<size_t>(fb1.offset) +
                                             static_cast<size_t>(fb1.stride) * static_cast<size_t>(fb1.height);
                    void* redrawMap = mmap(nullptr, redrawLen, PROT_READ | PROT_WRITE, MAP_SHARED, fb1.fd, 0);
                    if (redrawMap != MAP_FAILED)
                    {
                        drawClientPatternToDmaBuf(patternToShow,
                                                  static_cast<uint8_t*>(redrawMap),
                                                  fb1.stride, fb1.width, fb1.height, fb1.offset,
                                                  255, 165, 0);
                        munmap(redrawMap, redrawLen);
                    }

                    bool accepted = false;
                    UT_ASSERT_TRUE(graphicsClient.commitGraphicsFbBuffer(fb1.graphicsFbId, accepted));
                    UT_ASSERT_TRUE(accepted) << "commitGraphicsFbBuffer interactive pattern failed for plane: " << index;
                    std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));

                    char prompt[256];
                    snprintf(prompt, sizeof(prompt),
                             "Validate %s (plane %d): Is the %s visible? (yes = next image)",
                             mPlaneConfig.testName.c_str(), index,
                             getGraphicsClientPatternLabel(patternToShow));
                    while (!askUserYesNo(prompt))
                    {
                        UT_LOG_INFO("Waiting for user confirmation. Keeping %s on plane %d...",
                                    getGraphicsClientPatternLabel(patternToShow), index);
                        std::this_thread::sleep_for(std::chrono::milliseconds(mPlaneConfig.delay_between_steps));
                    }
                }

                /* fb1 is on display; clear the screen with fb2 (released) before destroying the buffers */
                UT_LOG_INFO("Clearing graphics plane %d with a transparent buffer before destroying the buffers", index);
                UT_ASSERT_TRUE(graphicsClient.commitTransparentBuffer(fb2))
                    << "Transparent buffer commit failed for plane: " << index;

                UT_ASSERT_TRUE(graphicsClient.destroyGraphicsFbBuffer(fb1.graphicsFbId))
                    << "destroyGraphicsFbBuffer FB1 failed for plane: " << index;
                UT_ASSERT_TRUE(graphicsClient.destroyGraphicsFbBuffer(fb2.graphicsFbId))
                    << "destroyGraphicsFbBuffer FB2 failed for plane: " << index;
                close(fb1.fd);
                close(fb2.fd);
                graphicsClient.disconnectPlaneControlProvider();
                continue;
            }
        } // for each graphicsPlaneIndex
    } // isGraphicsPlaneTestName

    if (mPlaneConfig.testName == "Planecontrol_Vsync")
    {
        // Vsync ToDo
    }

    stopInputSources();
    stopOutputPaths();
}

/** @} */ // End of Plane_Control_Halif_Test_TestClass
/** @} */ // End of Plane_Control_Halif_Test
/** @} */ // End of Plane_Control
