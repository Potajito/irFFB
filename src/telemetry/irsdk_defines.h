/*
Copyright (c) 2013, iRacing.com Motorsport Simulations, LLC.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of iRacing.com Motorsport Simulations nor the
      names of its contributors may be used to endorse or promote products
      derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#pragma once

#include <cstdint>
#include <cstring>

inline constexpr const char* IRSDK_MIRROR_PATH = "/dev/shm/irsdk_mirror";

inline constexpr int IRSDK_MAX_BUFS   = 4;
inline constexpr int IRSDK_MAX_STRING = 32;
inline constexpr int IRSDK_MAX_DESC   = 64;

inline constexpr int   IRSDK_UNLIMITED_LAPS = 32767;
inline constexpr float IRSDK_UNLIMITED_TIME = 604800.0f;
inline constexpr int   IRSDK_VER            = 2;

enum irsdk_StatusField : int32_t
{
    irsdk_stConnected = 1
};

enum irsdk_VarType : int32_t
{
    // 1 byte
    irsdk_char = 0,
    irsdk_bool,

    // 4 bytes
    irsdk_int,
    irsdk_bitField,
    irsdk_float,

    // 8 bytes
    irsdk_double,

    irsdk_ETCount
};

inline constexpr int irsdk_VarTypeBytes[irsdk_ETCount] =
{
    1, // irsdk_char
    1, // irsdk_bool
    4, // irsdk_int
    4, // irsdk_bitField
    4, // irsdk_float
    8  // irsdk_double
};

enum irsdk_EngineWarnings : uint32_t
{
    irsdk_waterTempWarning    = 0x01,
    irsdk_fuelPressureWarning = 0x02,
    irsdk_oilPressureWarning  = 0x04,
    irsdk_engineStalled       = 0x08,
    irsdk_pitSpeedLimiter     = 0x10,
    irsdk_revLimiterActive    = 0x20,
};

enum irsdk_TrkLoc : int32_t
{
    irsdk_NotInWorld = -1,
    irsdk_OffTrack,
    irsdk_InPitStall,
    irsdk_AproachingPits,
    irsdk_OnTrack
};

struct irsdk_varHeader
{
    int32_t type;       // irsdk_VarType
    int32_t offset;     // offset from start of buffer row
    int32_t count;      // number of entries (array)
    bool countAsTime;
    char pad[3];        // 16-byte align

    char name[IRSDK_MAX_STRING];
    char desc[IRSDK_MAX_DESC];
    char unit[IRSDK_MAX_STRING];

    void clear()
    {
        type = 0;
        offset = 0;
        count = 0;
        countAsTime = false;
        std::memset(pad, 0, sizeof(pad));
        std::memset(name, 0, sizeof(name));
        std::memset(desc, 0, sizeof(desc));
        std::memset(unit, 0, sizeof(unit));
    }
};

struct irsdk_varBuf
{
    int32_t tickCount;  // used to detect changes in data
    int32_t bufOffset;  // offset from header
    int32_t pad[2];     // 16-byte align
};

struct irsdk_header
{
    int32_t ver;                // this api header version, see IRSDK_VER
    int32_t status;             // bitfield using irsdk_StatusField
    int32_t tickRate;           // ticks per second (60 or 360 etc)

    // session information, updated periodically
    int32_t sessionInfoUpdate;  // Incremented when session info changes
    int32_t sessionInfoLen;     // Length in bytes of session info string
    int32_t sessionInfoOffset;  // Session info, encoded in YAML format

    // State data, output at tickRate
    int32_t numVars;            // length of array pointed to by varHeaderOffset
    int32_t varHeaderOffset;    // offset to irsdk_varHeader[numVars] array

    int32_t numBuf;             // <= IRSDK_MAX_BUFS (3 for now)
    int32_t bufLen;             // length in bytes for one line
    int32_t pad1[2];            // 16-byte align
    irsdk_varBuf varBuf[IRSDK_MAX_BUFS];
};

static_assert(sizeof(irsdk_varHeader) == 144, "irsdk_varHeader size mismatch");
static_assert(sizeof(irsdk_varBuf) == 16, "irsdk_varBuf size mismatch");
static_assert(sizeof(irsdk_header) == 112, "irsdk_header size mismatch");
