/**
 *  If not stated otherwise in this file or this component's LICENSE
 *  file the following copyright and licenses apply:
 *
 *  Copyright 2026 RDK Management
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
#ifndef VTS_PLANECONTROL_PLAYBACK_H
#define VTS_PLANECONTROL_PLAYBACK_H

#include "vts_videodecoder.h"
#include <functional>
#include <string>

struct PlaneControlPlaybackResult
{
    int32_t framesDecoded = -1;
    int32_t decodeErrors = -1;
    int32_t framesDropped = -1;
    int32_t decoderErrors = -1;
    int32_t underflows = -1;
    bool firstFrameRendered = false;
    bool endOfStream = false;
};

// Uses the plane-control L3 configuration, discovery, mapping and cleanup.
void vts_planecontrol_playback(
    const char* scenario, const std::string& stream,
    const std::function<bool(videoDecoderTestConfiguration_t&)>& prepare,
    const std::function<void(const PlaneControlPlaybackResult&)>& completed);

#endif
