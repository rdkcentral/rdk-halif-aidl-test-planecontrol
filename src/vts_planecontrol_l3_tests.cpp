/*
 * If not stated otherwise in this file or this component's LICENSE file the
 * following copyright and licenses apply:
 *
 * Copyright 2016 RDK Management
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
*/

/**
 * @addtogroup HPK Hardware Porting Kit
 * @{
 *
 */

/**
 * @addtogroup PLANE_CONTROL Plane Control Module
 * @{
 *
 */

/**
 * @defgroup PLANE_CONTROL_HALTEST Plane Control HAL Tests
 * @{
 *
 */

/**
 * @defgroup PLANE_CONTROL_HALTEST_L3 Plane Control HAL Tests L3 File
 * @{
 * @parblock
 *
 * ### L3 Test Cases for Plane Control HAL :
 *
 * This module includes Level 3 functional tests (success and failure scenarios).
 * This is to ensure that the API meets the operational requirements of the module across all vendors.
 *
 * **Pre-Conditions:** @n
 * **Dependencies:** None@n
 *
 * @endparblock
 *
 */

/**
 * @file vts_planecontrol_l3_tests.cpp
 *
 */
#include "vts_videosink_helper_functions.h"
#include "vts_videosink_parse_hfp.h"
#include "vts_videosink_test.h"
#include "vts_planecontrol_parse_testconfig.h"
#include "vts_planecontrol_graphicscontroller.h"
#include "vts_videosink.h"
#include "vts_videodecoder.h"
#include "vts_planecontrol.h"
#include "vts_planecontrol_test.h"
#include "vts_planecontrol_playback.h"
#include "vts_hdmioutput.h"
#include <algorithm>
#include <condition_variable>
#include <iterator>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <cerrno>
#include <cinttypes>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <cstdio>

using namespace std::chrono;
using namespace std;


/* Test class registration with UT_Core */
UT_ADD_TEST_TO_GROUP(VTS_L3_PlaneControl, UT_TESTS_L3)

static const char *gModuleName = "planecontrol";
static const char *gVideoDecoderModuleName = "videodecoder";
static const char *gTestGroup = "L3";
static IAVBufferHelper* gAVbufferHelper;

static const char *kPlanecontrolGraphicsplaneClient = "Planecontrol_Graphicsplane_Client";

// videoPlaneIndex, graphicsPlaneIndex and planeMapping are defined in vts_planecontrol_test.cpp
extern std::vector<int> videoPlaneIndex;
extern std::vector<int> graphicsPlaneIndex;
extern std::vector<com::rdk::hal::planecontrol::SourcePlaneMapping> planeMapping;

static sp<IAVBuffer> vts_avbuffer_getService()
{
    return
        android::interface_cast<IAVBuffer>(
            android::defaultServiceManager()->getService(
                android::String16(IAVBuffer::serviceName().c_str())
            )
        );
}


// PlaneControlTest constructor, checkPlaneMappings and PlaneControlTest::run()
// are implemented in vts_planecontrol_test.cpp

class VTS_L3_PlaneControl : public UTCore
{
public:
    VTS_L3_PlaneControl() : UTCore() {};

    ~VTS_L3_PlaneControl() override = default;

    vector<tuple<IVideoSink::Id, sp<IVideoSink>, sp<VideoSinkControllerListener>, sp<VideoSinkEventListener>>> mVideoSinkList;
    vector<tuple<IVideoDecoder::Id, sp<IVideoDecoder>, sp<VideoDecoderControllerListener>, sp<VideoDecoderEventListener>, videodecoder::Capabilities*>> mVideoDecoderList;
    vector<PlaneControlHDMIInputEntry> mHDMIInputList;
    vector<PlaneControlCompositeInputEntry> mCompositeInputList;
    vector<PlaneControlHDMIOutputEntry> mHDMIOutputList;
    sp<IAVBuffer> mAVBufferManager;
    sp<ValidPlaneControlListener> mPlaneControlListener;
    bool aidlReturn = false;
    bool mPlaneListenerRegistered = false;
    IAVBufferHelper* mAVbufferHelper = nullptr;
    std::function<void(const PlaneControlPlaybackResult&)> mPlaybackCompleted;

    void SetUp() override
    {
        mAVBufferManager = vts_avbuffer_getService();
        mPlaneControlListener = new ValidPlaneControlListener();

        if (mAVBufferManager == nullptr) {
                UT_FAIL_FATAL("AVBuffer Service not available");
        }

        if (gVideoDecoderManager == nullptr) {
                UT_FAIL_FATAL("VideoDecoder Service not available");
        }

        if (gVideoSinkManager == nullptr) {
                UT_FAIL_FATAL("VideoSink Service not available");
        }

        if (gPlaneControlservice == nullptr) {
                UT_FAIL_FATAL("PlaneControl Service not available");
        }

        if (gPlaneControlTestConfiguration == nullptr) {
            UT_FAIL_FATAL("PlaneControl test configuration handle is null. Ensure vts_l3_PlaneControl_test_config.yaml is available from the test runtime working directory.");
        }
        if(gHdmiInputManager == NULL)
        {
            UT_LOG_WARNING("HDMI Input Manager Service not available");
        }
        if(gCOMPOSITEINPUTHandle == NULL)
        {
            UT_LOG_WARNING("Composite Input Manager Service not available");
        }

        vector<IVideoSink::Id> sinkIds;
        vector<IVideoDecoder::Id> videoDecoderIds;
        vector<hdmiinput::IHDMIInput::Id> hdmiInputIds;
        vector<int32_t> compositeInputPortIds;

        mAVbufferHelper = getAVBufferHelperInstance();

        if (mAVbufferHelper == nullptr) {
                UT_FAIL_FATAL("AVBuffer Helper not available");
        }

        /*Get the Video Sink IDs*/
        VIDEOSINK_MANAGER_GETVIDEOSINKIDS(sinkIds);

        if(getVideoDecoderService() != UT_STATUS_OK)
        {
            UT_LOG_ERROR("getVideoDecoderService failed %d",__LINE__);
        }
        else
        {
            /*Get the Video Decoder IDs*/
            VIDEODECODER_MANAGER_GETVIDEODECODERIDS(videoDecoderIds);

            android::ProcessState::self()->startThreadPool();

            for (const auto& _videoDecoderId : videoDecoderIds)
            {
                sp<IVideoDecoder> videoDecoder;

                videodecoder::Capabilities* videoDecoderCapabilities = new videodecoder::Capabilities();

                sp<VideoDecoderEventListener> videoDecoderEventListener = new VideoDecoderEventListener();

                sp<VideoDecoderControllerListener> videoDecoderControlListener = new VideoDecoderControllerListener();

                /*Get Video Decoder details*/
                VIDEODECODER_MANAGER_GETVIDEODECODER(_videoDecoderId, videoDecoder);

                /*Register the events */
                VIDEODECODER_REGISTER_EVENT_SUCCESS(videoDecoder, videoDecoderEventListener);

                /*Get PlaneCapabilities of Video Decoder */
                VIDEODECODER_GETCAPABILITIES(videoDecoder, videoDecoderCapabilities);

                mVideoDecoderList.push_back({_videoDecoderId, videoDecoder, videoDecoderControlListener, videoDecoderEventListener, videoDecoderCapabilities});
            }
        }

        for(const auto& _sinkId: sinkIds)
        {

            sp<IVideoSink> videoSink;

            sp<VideoSinkEventListener> videoSinkEventListener = new VideoSinkEventListener();

            sp<VideoSinkControllerListener> videoSinkControlListener = new VideoSinkControllerListener();

            videoSinkControlListener->setSinkID(_sinkId.value);
            videoSinkEventListener->setSinkID(_sinkId.value);

            /* Get Video Sink handle */
            VIDEOSINK_MANAGER_GETVIDEOSINK(_sinkId, videoSink);

            /* Register events */
            VIDEOSINK_REGISTER_EVENT_SUCCESS(videoSink, videoSinkEventListener);

            //TODO: VideoSink Get capabilities are yet to implement in the video sink

            mVideoSinkList.push_back({_sinkId, videoSink, videoSinkControlListener, videoSinkEventListener});
        }

        if(gHdmiInputManager != NULL)
        {
            /* Get the HDMI INPUT IDs */
            HDMIINPUT_MANAGER_GETHDMIINPUTIDS(hdmiInputIds);
            UT_LOG_INFO("HDMI Inputs Found: %d", static_cast<int>(hdmiInputIds.size()));
            for (const auto& id : hdmiInputIds)
            {
                android::sp<hdmiinput::IHDMIInput> hdmiInput;

                HDMIINPUT_MANAGER_GETHDMIINPUT_SUCCESS(id, hdmiInput);

                sp<HDMIInputControllerListener> controllerListener = new HDMIInputControllerListener();
                sp<HDMIInputEventListener> eventListener = new HDMIInputEventListener();
                hdmiinput::Capabilities capabilities;
                android::sp<hdmiinput::IHDMIInputController> controller;

                HDMIINPUT_GET_CAPABILITIES(hdmiInput, &capabilities);

                // Register an event listener
                HDMIINPUT_REGISTEREVENT_SUCCESS(hdmiInput, eventListener);

                // Open the HDMI input port
                HDMIINPUT_OPEN_SUCCESS(hdmiInput, controllerListener, controller, true);

                PlaneControlHDMIInputEntry entry;
                entry.id = id;
                entry.input = hdmiInput;
                entry.controlListener = controllerListener;
                entry.eventListener = eventListener;
                entry.controller = controller;
                entry.capabilities = capabilities;
                mHDMIInputList.push_back(std::move(entry));
            }
        }

        if(gCOMPOSITEINPUTHandle != NULL)
        {
            /* Get the Composite Input Port IDs */
            COMPOSITEINPUT_GET_PORT_IDS(gCOMPOSITEINPUTHandle, compositeInputPortIds);
            UT_LOG_INFO("Composite Input Ports Found: %d", static_cast<int>(compositeInputPortIds.size()));
            for (const auto& id : compositeInputPortIds)
            {
                android::sp<compositeinput::ICompositeInputPort> compositeInputport;
                auto controllerListener = android::sp<CompositeInputControllerListener>::make();
                auto eventListener      = android::sp<CompositeInputEventListener>::make();
                android::sp<ICompositeInputController> controller;

                COMPOSITEINPUT_GET_PORT(gCOMPOSITEINPUTHandle, id, compositeInputport);

                COMPOSITEINPUT_REGISTER_EVENT_LISTENER(compositeInputport, eventListener);

                COMPOSITEINPUT_OPEN(compositeInputport, controllerListener, controller);

                PlaneControlCompositeInputEntry entry;
                entry.portId = id;
                entry.inputPort = compositeInputport;
                entry.controlListener = controllerListener;
                entry.eventListener = eventListener;
                entry.controller = controller;
                mCompositeInputList.push_back(std::move(entry));
            }
        }

        /* HDMI outputs (STB display path), opened like the audio mixer test; a panel has none */
        if (gHDMIOUTPUTHandle != NULL)
        {
            vector<hdmioutput::IHDMIOutput::Id> hdmiOutputIds;
            HDMIOUTPUT_GET_HDMIOUTPUT_IDS(gHDMIOUTPUTHandle, hdmiOutputIds);
            UT_LOG_INFO("HDMI Outputs Found: %d", static_cast<int>(hdmiOutputIds.size()));
            for (const auto& id : hdmiOutputIds)
            {
                PlaneControlHDMIOutputEntry entry;
                entry.id = id;
                HDMIOUTPUT_GET_HDMIOUTPUT(gHDMIOUTPUTHandle, id, entry.output);
                /* open() is allowed only in CLOSED: an output already in use is left out (neither opened nor closed here) */
                hdmioutput::State state = hdmioutput::State::UNKNOWN;
                HDMIOUTPUT_GET_STATE(entry.output, state);
                if (state != hdmioutput::State::CLOSED)
                {
                    UT_LOG_WARNING("HDMI output %d is already in use (state %d), not opened by the test",
                                   id.value, static_cast<int>(state));
                    continue;
                }
                entry.controlListener = new HDMIOutputControllerListener();
                entry.controlListener->setHDMIOutput(entry.output);
                entry.eventListener = new HDMIOutputEventListener();

                bool registerResult = false;
                HDMIOUTPUT_REGISTER_EVENT_LISTENER(entry.output, entry.eventListener, registerResult);
                UT_ASSERT_TRUE(registerResult);
                HDMIOUTPUT_OPEN(entry.output, entry.controlListener, entry.controller);
                UT_ASSERT_NOT_EQUAL(entry.controller, nullptr);
                /* open() goes through OPENING; start() needs READY */
                waitForHDMIOutputState(entry.output, hdmioutput::State::READY);
                mHDMIOutputList.push_back(std::move(entry));
            }
        }


        ::android::binder::Status planeListenerStatus =
            gPlaneControlservice->registerListener(mPlaneControlListener, &aidlReturn);
        if (!planeListenerStatus.isOk() || !aidlReturn)
        {
            bool unregisterResult = false;
            ::android::binder::Status unregisterStatus =
                gPlaneControlservice->unregisterListener(mPlaneControlListener, &unregisterResult);
            UT_LOG_WARNING("registerListener first-attempt failed (isOk=%d, exception=%d, result=%d); trying after unregister", planeListenerStatus.isOk(), planeListenerStatus.exceptionCode(), aidlReturn);
            UT_LOG_WARNING("cleanup unregister status (isOk=%d, exception=%d, result=%d)", unregisterStatus.isOk(), unregisterStatus.exceptionCode(), unregisterResult);
            planeListenerStatus = gPlaneControlservice->registerListener(mPlaneControlListener, &aidlReturn);
        }

        mPlaneListenerRegistered = planeListenerStatus.isOk() && (planeListenerStatus.exceptionCode() == Status::EX_NONE) && aidlReturn;
        UT_ASSERT_TRUE(planeListenerStatus.isOk()) << "registerListener binder call failed";
        UT_ASSERT_EQUAL(Status::EX_NONE, planeListenerStatus.exceptionCode()) << "registerListener returned an exception";
        UT_ASSERT_TRUE(aidlReturn) << "registerEventListener returned false";
    }

    bool isVideoSinkUsable(const IVideoSink::Id& sinkId)
    {
        return std::any_of(mVideoSinkList.begin(), mVideoSinkList.end(),
            [&sinkId](const auto& sinkEntry)
            {
                const auto& [id, sinkHandle, controlListener, eventListener] = sinkEntry;
                (void)controlListener;
                (void)eventListener;
                return id.value == sinkId.value && sinkHandle != nullptr;
            });
    }

    bool isVideoDecoderUsable(const IVideoDecoder::Id& decoderId)
    {
        return std::any_of(mVideoDecoderList.begin(), mVideoDecoderList.end(),
            [&decoderId](const auto& decoderEntry)
            {
                const auto& [id, decoderHandle, controlListener, eventListener, capabilities] = decoderEntry;
                (void)controlListener;
                (void)eventListener;
                (void)capabilities;
                return id.value == decoderId.value && decoderHandle != nullptr;
            });
    }

    void runPlaneControlTest(videoDecoderTestConfiguration_t testConfig,
                             videoDecoderTestConfiguration_t sinkConfig,
                             planeControlTestConfig_t planeConfig,
                             bool secureDecode)
    {
        try
        {
            for (size_t i = 0; i< planeConfig.planeMappings.size();i++)
            {
                IVideoSink::Id sinkId;
                sp<IVideoSink> sinkHandle;
                sp<VideoSinkControllerListener> sinkControlListener;
                sp<VideoSinkEventListener> sinkEventListener;
                IVideoDecoder::Id decoderId;
                sp<IVideoDecoder> decoderHandle;
                sp<VideoDecoderControllerListener> decoderControlListener;
                sp<VideoDecoderEventListener> decoderEventListener;
                std::unique_ptr<std::thread> sinkThread = nullptr;
                std::unique_ptr<std::thread> decoderThread = nullptr;
                std::unique_ptr<VideoSinkTest> sinkTest = nullptr;
                std::unique_ptr<videoDecoderTest> decodeTest = nullptr;
                bool foundDecoder = false;
                bool foundSink = false;
                bool decoderSupportsSecure = false;
                if (planeConfig.planeMappings[i].sourceType == ::com::rdk::hal::planecontrol::SourceType::VIDEO_SINK)
                {
                    for (const auto &[_sinkId, _sinkHandle, _controlListener, _eventListener] : mVideoSinkList)
                    {
                        if (planeConfig.planeMappings[i].sourceIndex != _sinkId.value)
                        {
                            UT_LOG_INFO("[SinkID: %d] is not as per configuration, skipping.", _sinkId.value);
                            continue;
                        }
                        if (isVideoSinkUsable(_sinkId))
                        {
                            sinkId = _sinkId;
                            sinkHandle = _sinkHandle;
                            sinkControlListener = _controlListener;
                            sinkEventListener = _eventListener;
                            foundSink = true;
                            UT_LOG_INFO("[SinkID: %d] is available", _sinkId.value);
                            break;
                        }
                    }
                    if (!foundSink)
                    {
                        UT_LOG_WARNING("No usable Sink found");
                        continue;
                    }
                    // Find a usable decoder

                    for (const auto &[_decoderId, _decoderHandle, _controlListener, _eventListener, _capabilities] : mVideoDecoderList)
                    {
                        if (planeConfig.decoderIds[i] != _decoderId.value)
                        {
                            UT_LOG_INFO("[DecoderID: %d] is not as per configuration, skipping.", _decoderId.value);
                            continue;
                        }
                        if (isVideoDecoderUsable(_decoderId))
                        {
                            if (mPlaybackCompleted &&
                                !checkDecoderSupportsConfig(_decoderId, _capabilities, testConfig, false))
                                continue;
                            decoderId = _decoderId;
                            decoderHandle = _decoderHandle;
                            decoderControlListener = _controlListener;
                            decoderEventListener = _eventListener;
                            decoderSupportsSecure =
                                _capabilities != nullptr && _capabilities->supportsSecure;
                            foundDecoder = true;
                            break;
                        }
                    }

                    if (!foundDecoder)
                    {
                        UT_LOG_WARNING("No usable decoder found");
                        continue;
                    }


                    IAVClock::Id clockId;
                    if (mPlaybackCompleted && gVideosinks_hfp.availableClocks_hfp.empty())
                    {
                        UT_LOG_WARNING("No AV clock available for video playback");
                        continue;
                    }
                    if (!gVideosinks_hfp.availableClocks_hfp.empty())
                    {
                        clockId.value = gVideosinks_hfp.availableClocks_hfp[0];
                    }
                    else
                    {
                        clockId.value = IAVClock::Id::UNDEFINED;
                    }

                    // planecontrol maps a video plane, so the sink reports first frame rendered once it is mapped
                    const bool isPlaneMapped = true;
                    sinkTest = std::make_unique<VideoSinkTest>(sinkId, sinkHandle, decoderHandle, sinkControlListener, sinkEventListener,
                                       decoderControlListener, mAVBufferManager, decoderId, clockId, sinkConfig, false,
                                       isPlaneMapped);
                    if (planeConfig.testName == "Planecontrol_Swapping")
                    {
                        /* The swap happens during playback: the sink may not present the frames due while the planes
                         * are reconfigured, so FRAMES_PRESENTED can be lower than FRAMES_RECEIVED */
                        sinkTest->allowPresentationLossDuringPlaneSwap();
                    }

                    bool isSinkAttached = (sinkHandle != nullptr);
                    const bool effectiveSecureDecode = secureDecode && decoderSupportsSecure;
                    UT_LOG_INFO("[DecoderID: %d] requested secure=%d; using secure=%d",
                                decoderId.value, secureDecode, effectiveSecureDecode);
                    decodeTest = std::make_unique<videoDecoderTest>(decoderId, decoderHandle, decoderControlListener,
                                           decoderEventListener, mAVBufferManager, effectiveSecureDecode,
                                           testConfig, mAVbufferHelper, isSinkAttached);
                    if (PlaneControlTest::pausesOnLastFrame(planeConfig.testName))
                    {
                        sinkTest->enablePauseOnLastFrame();
                    }

                    decoderControlListener->resetQueues();
                    if (mPlaybackCompleted)
                        decoderEventListener->resetQueues();
                    sinkControlListener->resetFirstFrameRendered();
                    sinkEventListener->resetFirstFrameRendered();

                    // rdk-halif-aidl 0.23.0: the sink reads the vendor-selected mode on the first decoded frame
                    sinkThread = std::make_unique<std::thread>(&VideoSinkTest::run, sinkTest.get());
                    decoderThread = std::make_unique<std::thread>(&videoDecoderTest::run, decodeTest.get());

                    // rdk-halif-aidl 0.23.0: FFR is reported only once a video plane is mapped,
                    // so it is waited for in PlaneControlTest::run() right after the mapping

                }
                try
                {
                    PlaneControlTest planeControlTest(
                        planeConfig, mHDMIInputList, mCompositeInputList, mHDMIOutputList);
                    if (sinkThread != nullptr)
                    {
                        planeControlTest.setFirstFrameRenderedWait([&]() {
                            return sinkControlListener->waitForFFR(std::chrono::seconds(10)) ||
                                   sinkEventListener->waitForFFR(std::chrono::seconds(10));
                        });
                    }
                    if (sinkTest != nullptr && PlaneControlTest::pausesOnLastFrame(planeConfig.testName))
                    {
                        planeControlTest.setPausedPictureWait([&]() {
                            return sinkTest->waitUntilPaused(std::chrono::seconds(10));
                        });
                    }
                    planeControlTest.run();
                }
                catch (...)
                {
                    if (sinkTest != nullptr)
                    {
                        sinkTest->resumePlayback();
                    }
                    if ((sinkThread != nullptr) && sinkThread->joinable())
                    {
                        sinkThread->join();
                    }
                    if ((decoderThread != nullptr) && decoderThread->joinable())
                    {
                        decoderThread->join();
                    }
                    if (decodeTest != nullptr)
                    {
                        decodeTest->closeDecoderSession();
                    }
                    throw;
                }
                /* All questions are answered: let the video end */
                if (sinkTest != nullptr)
                {
                    sinkTest->resumePlayback();
                }
                if ((sinkThread != nullptr) && sinkThread->joinable())
                {
                    sinkThread->join();
                }
                if ((decoderThread != nullptr) && decoderThread->joinable())
                {
                    decoderThread->join();
                }
                PlaneControlPlaybackResult playbackResult;
                const bool hasPlaybackCompleted = mPlaybackCompleted != nullptr;
                if (hasPlaybackCompleted && decodeTest != nullptr)
                {
                    decodeTest->getDecoderMetrics(playbackResult.framesDecoded,
                                                  playbackResult.decodeErrors,
                                                  playbackResult.framesDropped);
                    playbackResult.decoderErrors = decoderEventListener->getErrorCount();
                    playbackResult.firstFrameRendered = !sinkEventListener->getFirstPTS().empty();
                    playbackResult.endOfStream = !sinkEventListener->getEosPTS().empty();
                    playbackResult.underflows = sinkEventListener->getUnderflowCount();
                }
                if (decodeTest != nullptr)
                {
                    decodeTest->closeDecoderSession();
                }
                if (!planeConfig.planeMappings.empty())
                {
                    /* The sink is already closed here and the HAL may have dropped its mapping: unmap only the
                     * sources that are still mapped, so the cleanup does not fail on an already unmapped source */
                    std::vector<::com::rdk::hal::planecontrol::SourcePlaneMapping> currentMappings;
                    ::android::binder::Status getStatus =
                        gPlaneControlservice->getVideoSourceDestinationPlaneMapping(&currentMappings);
                    if (!getStatus.isOk())
                    {
                        UT_LOG_WARNING("getVideoSourceDestinationPlaneMapping failed before unmap; trying to unmap all configured sources");
                    }
                    auto isStillMapped = [&](const ::com::rdk::hal::planecontrol::SourcePlaneMapping& mapping)
                    {
                        if (!getStatus.isOk())
                        {
                            return true;
                        }
                        return std::any_of(currentMappings.begin(), currentMappings.end(),
                            [&mapping](const auto& current)
                            {
                                return current.sourceType == mapping.sourceType &&
                                       current.sourceIndex == mapping.sourceIndex &&
                                       current.destinationPlaneIndex >= 0;
                            });
                    };

                    std::vector<::com::rdk::hal::planecontrol::SourcePlaneMapping> unmapMappings;
                    for (const auto& mapping : planeConfig.planeMappings)
                    {
                        if (mapping.sourceType ==
                            ::com::rdk::hal::planecontrol::SourceType::NONE)
                        {
                            continue;
                        }
                        if (!isStillMapped(mapping))
                        {
                            UT_LOG_INFO("Source type %d index %d is no longer mapped, nothing to unmap",
                                        static_cast<int>(mapping.sourceType), mapping.sourceIndex);
                            continue;
                        }
                        {
                            auto unmap = mapping;
                            unmap.destinationPlaneIndex = -1;
                            unmapMappings.push_back(unmap);
                        }
                    }
                    if (!unmapMappings.empty())
                    {
                        bool unmapResult = false;
                        UT_LOG_INFO("Unmapping %zu source(s) after stream %s",
                                    unmapMappings.size(), testConfig.streamName.c_str());
                        PLANE_CONTROL_SET_VIDEO_SOURCE_MAPPING_POS(unmapMappings, unmapResult);
                    }
                }
                if (hasPlaybackCompleted)
                {
                    mPlaybackCompleted(playbackResult);
                }
            }
        }
        catch (const std::exception &ex)
        {
            UT_LOG_ERROR("Exception in runPlaneControlTest: %s", ex.what());
            UT_ASSERT_TRUE(false);
        }
        catch (...)
        {
            UT_LOG_ERROR("Unknown exception in runPlaneControlTest");
            UT_ASSERT_TRUE(false);
        }
    }

    void runSingleProcessTest(
        const char *testName, bool secureDecode = false,
        const std::string& stream = {},
        const std::function<bool(videoDecoderTestConfiguration_t&)>& prepare = {})
    {
        vector<videoDecoderTestConfiguration_t> decoderConfigs;
        vector<planeControlTestConfig_t> planeConfigs;

        const bool graphicsOnlyTest = isGraphicsPlaneTestName(testName != nullptr ? testName : "");

        UT_status_t planeConfigStatus =
                vts_planecontrol_parse_testconfig(gPlaneControlTestConfiguration, PLANE_CONTROL_MGR, gTestGroup, testName, planeConfigs);

        if (planeConfigs.empty())
        {
            std::string errorMsg = std::string("No valid plane control test configurations found - missing test streams or invalid configuration for test: ") + testName;
            UT_FAIL_FATAL(errorMsg.c_str());
            return;
        }

        /* Skip steps whose HDMI / composite input is not available or not connected (test setup, not HAL
         * behaviour; same as the audio mixer test) */
        planeConfigs.erase(
            std::remove_if(planeConfigs.begin(), planeConfigs.end(),
                [this](const auto& planeConfig)
                {
                    for (const auto& mapping : planeConfig.planeMappings)
                    {
                        if (mapping.sourceType == ::com::rdk::hal::planecontrol::SourceType::HDMI)
                        {
                            const auto input = std::find_if(mHDMIInputList.begin(), mHDMIInputList.end(),
                                [&mapping](const auto& entry) { return entry.id.value == mapping.sourceIndex; });
                            bool connected = false;
                            if (input != mHDMIInputList.end())
                            {
                                HDMIINPUT_GETCONNECTIONSTATE(input->controller, connected);
                            }
                            if (!connected)
                            {
                                UT_LOG_WARNING("Skipping step: HDMI input %d is not available or not connected",
                                               mapping.sourceIndex);
                                return true;
                            }
                        }
                        else if (mapping.sourceType == ::com::rdk::hal::planecontrol::SourceType::COMPOSITE)
                        {
                            const auto input = std::find_if(mCompositeInputList.begin(), mCompositeInputList.end(),
                                [&mapping](const auto& entry) { return entry.portId == mapping.sourceIndex; });
                            compositeinput::PortStatus portStatus;
                            portStatus.connected = false;
                            if (input != mCompositeInputList.end())
                            {
                                COMPOSITEINPUT_GET_STATUS(input->inputPort, portStatus);
                            }
                            if (!portStatus.connected)
                            {
                                UT_LOG_WARNING("Skipping step: composite input %d is not available or not connected",
                                               mapping.sourceIndex);
                                return true;
                            }
                        }
                    }
                    return false;
                }),
            planeConfigs.end());
        if (planeConfigs.empty())
        {
            UT_IGNORE_TEST() << "No step left to run: the required HDMI / composite inputs are not connected";
            return;
        }

        if (graphicsOnlyTest)
        {
            std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> capabilities;
            PLANE_CONTROL_GET_CAPABILITIES(capabilities);
            const bool hasGraphicsPlane = std::any_of(
                capabilities.begin(), capabilities.end(),
                [](const auto& capability)
                {
                    return capability.type ==
                           ::com::rdk::hal::planecontrol::PlaneType::GRAPHICS;
                });
            if (!hasGraphicsPlane)
            {
                UT_IGNORE_TEST() << "No GRAPHICS plane is advertised in the capabilities";
                return;
            }
        }
        if (std::strcmp(testName, "Planecontrol_Swapping") == 0)
        {
            std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> capabilities;
            PLANE_CONTROL_GET_CAPABILITIES(capabilities);
            const auto videoPlaneCount = std::count_if(
                capabilities.begin(), capabilities.end(), [](const auto& capability) {
                    return capability.type ==
                           ::com::rdk::hal::planecontrol::PlaneType::VIDEO;
                });
            if (videoPlaneCount < 2)
            {
                UT_IGNORE_TEST()
                    << "Planecontrol_Swapping requires at least two VIDEO planes; platform advertises "
                    << videoPlaneCount;
                return;
            }
        }

        UT_LOG_INFO("vts_videodecoder_parse_testconfig for testName=%s, gTestGroup=%s, gVideoDecoderModuleName=%s",
                testName, gTestGroup, gVideoDecoderModuleName);
        vts_videodecoder_parse_testconfig(gPlaneControlTestConfiguration, PLANE_CONTROL_MGR,
                          gTestGroup, testName, decoderConfigs);

        UT_LOG_INFO("decoderConfigs.size()=%zu, planeConfigs.size()=%zu", decoderConfigs.size(), planeConfigs.size());
        if (decoderConfigs.empty())
        {
            UT_FAIL_FATAL("No decoder configurations found for Plane Control test");
            return;
        }
        if (prepare && std::none_of(decoderConfigs.begin(), decoderConfigs.end(),
            [&](const auto& entry) { return entry.streamName == stream; }))
            UT_FAIL_FATAL("Requested video stream is not configured for the selected scenario");
        /* Steps that map a source type the destination VIDEO plane does not advertise (PlaneCapabilities.sourceTypes)
         * are skipped for every test, like the HDMI / composite connection filter above */
        {
            std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> capabilities;
            PLANE_CONTROL_GET_CAPABILITIES(capabilities);
            std::vector<::com::rdk::hal::planecontrol::PlaneCapabilities> videoCapabilities;
            std::copy_if(
                capabilities.begin(), capabilities.end(),
                std::back_inserter(videoCapabilities), [](const auto& capability) {
                    return capability.type ==
                           ::com::rdk::hal::planecontrol::PlaneType::VIDEO;
                });
            planeConfigs.erase(
                std::remove_if(planeConfigs.begin(), planeConfigs.end(),
                    [&videoCapabilities](const auto& planeConfig)
                    {
                        for (const auto& mapping : planeConfig.planeMappings)
                        {
                            if (mapping.sourceType == ::com::rdk::hal::planecontrol::SourceType::NONE)
                            {
                                continue; /* no source mapped (e.g. graphics plane tests) */
                            }
                            if (mapping.destinationPlaneIndex < 0 ||
                                static_cast<size_t>(mapping.destinationPlaneIndex) >=
                                    videoCapabilities.size())
                            {
                                UT_LOG_INFO(
                                    "Skipping mapping for unavailable VIDEO plane slot=%d",
                                    mapping.destinationPlaneIndex);
                                return true;
                            }
                            const auto& capability =
                                videoCapabilities[mapping.destinationPlaneIndex];
                            const bool sourceSupported =
                                std::find(capability.sourceTypes.begin(),
                                          capability.sourceTypes.end(),
                                          mapping.sourceType) !=
                                capability.sourceTypes.end();
                            if (!sourceSupported)
                            {
                                const std::string sourceTypeName =
                                    sourceTypeToString(mapping.sourceType);
                                UT_LOG_INFO(
                                    "Skipping unsupported mapping sourceType=%s, sourceIndex=%d, planeIndex=%d",
                                    sourceTypeName.c_str(), mapping.sourceIndex,
                                    capability.planeIndex);
                                return true;
                            }
                        }
                        return false;
                    }),
                planeConfigs.end());
            if (planeConfigs.empty())
            {
                UT_IGNORE_TEST() << "No step left to run: the configured source types are not supported by the planes";
                return;
            }
        }
        /* Combine after the capability filter so a supported mapping becomes the session's base */
        if (std::strcmp(testName, "Planecontrol_WindowSize") == 0 &&
            planeConfigs.size() > 1)
        {
            auto combinedConfig = planeConfigs.front();
            for (size_t configIndex = 1; configIndex < planeConfigs.size(); ++configIndex)
            {
                combinedConfig.size.insert(combinedConfig.size.end(),
                                           planeConfigs[configIndex].size.begin(),
                                           planeConfigs[configIndex].size.end());
            }
            UT_LOG_INFO("Combined %zu WindowSize configurations into one media session with %zu size steps",
                        planeConfigs.size(), combinedConfig.size.size());
            planeConfigs.assign(1, std::move(combinedConfig));
        }
        for (size_t i = 0; i < decoderConfigs.size(); ++i)
        {
            std::set<std::tuple<int32_t, int32_t, int32_t, uint32_t>>
                streamVideoMappings;
            auto& decoderConfig = decoderConfigs[i];
            if (prepare)
            {
                if (decoderConfig.streamName != stream)
                    continue;
                if (!prepare(decoderConfig))
                {
                    UT_FAIL_FATAL("Unable to prepare video playback stream");
                }
            }
            for (size_t j = 0; j < planeConfigs.size(); ++j)
            {
                auto& planeConfig = planeConfigs[j];
                if (prepare && (planeConfig.planeMappings.size() != 1 ||
                    planeConfig.decoderIds.size() != 1 ||
                    planeConfig.planeMappings[0].sourceType !=
                        ::com::rdk::hal::planecontrol::SourceType::VIDEO_SINK))
                    continue;
                if (std::strcmp(testName, "Planecontrol_Mapping") == 0 &&
                    planeConfig.planeMappings.size() == 1 &&
                    planeConfig.decoderIds.size() == 1 &&
                    planeConfig.planeMappings[0].sourceType ==
                        ::com::rdk::hal::planecontrol::SourceType::VIDEO_SINK)
                {
                    const auto& mapping = planeConfig.planeMappings[0];
                    const auto mappingKey = std::make_tuple(
                        static_cast<int32_t>(mapping.sourceType), mapping.sourceIndex,
                        mapping.destinationPlaneIndex, planeConfig.decoderIds[0]);
                    if (!streamVideoMappings.insert(mappingKey).second)
                    {
                        UT_LOG_INFO("Skipping duplicate VIDEO_SINK mapping for sourceIndex=%d, decoderId=%u",
                                    mapping.sourceIndex, planeConfig.decoderIds[0]);
                        continue;
                    }
                }
                runPlaneControlTest(decoderConfig, decoderConfig, planeConfig, secureDecode);
                if (prepare && (HasFailure() || IsSkipped()))
                    return;
            }
        }
    }

    void TearDown() override
    {
        for (const auto& [_sinkId, sink, videoSinkControlListener, videoSinkEventListener] : mVideoSinkList)
        {
            /* Un-register the events */
            VIDEOSINK_UNREGISTER_EVENT_SUCCESS(sink, videoSinkEventListener);
        }
        for (const auto& [_videoDecoderId, videoDecoder, videoDecoderControlListener, videoDecoderEventListener, videoDecoderCapabilities] : mVideoDecoderList)
        {
            VIDEODECODER_UNREGISTER_EVENT_SUCCESS(videoDecoder,videoDecoderEventListener);
            delete videoDecoderCapabilities;
        }
        for (auto& entry : mHDMIInputList)
        {
            HDMIINPUT_CLOSE_SUCCESS(entry.input, entry.controller, true);
            HDMIINPUT_UNREGISTEREVENT_SUCCESS(entry.input, entry.eventListener);
        }
        mHDMIInputList.clear();

        for (auto& entry : mCompositeInputList)
        {
            bool closed = false;
            COMPOSITEINPUT_CLOSE(entry.inputPort, entry.controller, closed);
            COMPOSITEINPUT_UNREGISTER_EVENT_LISTENER(entry.inputPort, entry.eventListener);
        }
        mCompositeInputList.clear();

        for (auto& entry : mHDMIOutputList)
        {
            bool closeResult = false;
            HDMIOUTPUT_CLOSE(entry.output, entry.controller, closeResult);
            UT_ASSERT_TRUE(closeResult);
            /* close() goes through CLOSING; the next SetUp() opens only outputs in CLOSED */
            waitForHDMIOutputState(entry.output, hdmioutput::State::CLOSED);
            bool unregisterResult = false;
            HDMIOUTPUT_UNREGISTER_EVENT_LISTENER(entry.output, entry.eventListener, unregisterResult);
            UT_ASSERT_TRUE(unregisterResult);
        }
        mHDMIOutputList.clear();

        if (mPlaneControlListener != nullptr && gPlaneControlservice != nullptr)
        {
            bool unregisterResult = false;
            ::android::binder::Status status =
                gPlaneControlservice->unregisterListener(mPlaneControlListener, &unregisterResult);

            if (mPlaneListenerRegistered)
            {
                UT_ASSERT_TRUE(status.isOk()) << "unregisterEventListener binder call failed";
                UT_ASSERT_EQUAL(Status::EX_NONE, status.exceptionCode()) << "unregisterEventListener returned an exception";
                UT_ASSERT_TRUE(unregisterResult) << "unregisterEventListener returned false";
            }
            else
            {
                UT_LOG_INFO("Skipping strict unregister assertions because listener registration was not successful (isOk=%d, exception=%d, result=%d)",
                            status.isOk(), status.exceptionCode(), unregisterResult);
            }
        }
        mVideoSinkList.clear();
        mVideoDecoderList.clear();

        /* rdk-halif-aidl 0.23.0: release the AV Buffer helper instance taken in SetUp() (null if SetUp() failed early) */
        if (mAVbufferHelper != nullptr)
        {
            releaseAVBufferHelperInstance(mAVbufferHelper);
            mAVbufferHelper = nullptr;
        }
        //TODO: check right place to call joinThreadPool
        //android::IPCThreadState::self()->joinThreadPool();

    }
};

void vts_planecontrol_playback(
    const char* scenario, const std::string& stream,
    const std::function<bool(videoDecoderTestConfiguration_t&)>& prepare,
    const std::function<void(const PlaneControlPlaybackResult&)>& completed)
{
    class Playback : public VTS_L3_PlaneControl
    {
        void TestBody() override {}
    } playback;
    struct Cleanup
    {
        Playback& playback;
        ~Cleanup() { playback.TearDown(); }
    } cleanup{playback};
    playback.SetUp();
    if (::testing::Test::HasFailure() || ::testing::Test::IsSkipped())
        return;
    size_t executions = 0;
    playback.mPlaybackCompleted = [&](const PlaneControlPlaybackResult& result) {
        ++executions;
        completed(result);
    };
    playback.runSingleProcessTest(scenario, false, stream, prepare);
    if (executions == 0 && !::testing::Test::HasFailure() && !::testing::Test::IsSkipped())
        UT_IGNORE_TEST() << "No usable video mapping for stream " << stream;
}

/**
 * @brief Test the plane's ability to map video sources
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 001@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Mapping)
{
    const char *testName = "Planecontrol_Mapping";

    runSingleProcessTest(testName);
}

/**
 * @brief Test the plane's ability to swap video sources to plane
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 002@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl,Planecontrol_Swapping)
{
    const char *testName = "Planecontrol_Swapping";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the plane's ability to set correct Aspect Ratio
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 003@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Aspectratio)
{
    const char *testName = "Planecontrol_Aspectratio";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the plane's ability to set Z Order
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 004@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Zorder)
{
    const char *testName = "Planecontrol_Zorder";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the plane's ability to set visibility of the plane
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 005@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Visibility)
{
    const char *testName = "Planecontrol_Visibility";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the plane's ability to set overscan
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 006@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Overscan)
{
    const char *testName = "Planecontrol_Overscan";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the plane's ability to set Alpha transparency
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 007@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Alpha)
{
    const char *testName = "Planecontrol_Alpha";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the controller's ability to set plane position
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 008@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Position)
{
    const char *testName = "Planecontrol_Position";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the controller's ability to set plane size
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 009@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_WindowSize)
{
    const char *testName = "Planecontrol_WindowSize";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the controller's ability to set the Dynamic Range
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 010@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Dynamicrange)
{
    const char *testName = "Planecontrol_Dynamicrange";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the Controller's ability to set Pixelformat
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 011@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Pixelformat)
{
    const char *testName = "Planecontrol_Pixelformat";

    runSingleProcessTest(testName);
}
/**
 * @brief Test the controller's ability to render graphics plane
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 012@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Graphicsplane_Client)
{
    const char *testName = kPlanecontrolGraphicsplaneClient;

    runSingleProcessTest(testName);
}
/**
 * @brief Test the controller's ability to report vsync delay
 *
 * **Test Group ID:** 003@n
 * **Test Case ID:** 013@n
 */
UT_ADD_TEST(VTS_L3_PlaneControl, Planecontrol_Vsync)
{
    const char *testName = "Planecontrol_Vsync";

    runSingleProcessTest(testName);
}
/** @} */ // End of PLANE_CONTROL_HALTEST L3 File
/** @} */ // End of PLANE_CONTROL_HALTEST
/** @} */ // End of PLANE_CONTROL Module
/** @} */ // End of HPK
