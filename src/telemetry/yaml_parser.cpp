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

#include "telemetry/yaml_parser.h"

#include <cstring>

namespace {

enum class YamlState {
    Space,
    Key,
    KeySep,
    Value,
    Newline
};

} // namespace

bool parseYaml(const char* data, const char* path, const char** val, int* len)
{
    if (!data || !path || !val || !len) {
        return false;
    }

    *val = nullptr;
    *len = 0;

    int depth = 0;
    YamlState state = YamlState::Space;

    const char* keystr = nullptr;
    int keylen = 0;

    const char* valuestr = nullptr;
    int valuelen = 0;

    const char* pathptr = path;
    int pathdepth = 0;

    while (*data) {
        switch (*data) {
        case ' ':
            if (state == YamlState::Newline) {
                state = YamlState::Space;
            }
            if (state == YamlState::Space) {
                depth++;
            } else if (state == YamlState::Key) {
                keylen++;
            } else if (state == YamlState::Value) {
                valuelen++;
            }
            break;

        case '-':
            if (state == YamlState::Newline) {
                state = YamlState::Space;
            }
            if (state == YamlState::Space) {
                depth++;
            } else if (state == YamlState::Key) {
                keylen++;
            } else if (state == YamlState::Value) {
                valuelen++;
            } else if (state == YamlState::KeySep) {
                state = YamlState::Value;
                valuestr = data;
                valuelen = 1;
            }
            break;

        case ':':
            if (state == YamlState::Key) {
                state = YamlState::KeySep;
                keylen++;
            } else if (state == YamlState::KeySep) {
                state = YamlState::Value;
                valuestr = data;
            } else if (state == YamlState::Value) {
                valuelen++;
            }
            break;

        case '\n':
        case '\r':
            if (state != YamlState::Newline) {
                if (depth < pathdepth) {
                    return false;
                }
                if (keylen && std::strncmp(keystr, pathptr, static_cast<size_t>(keylen)) == 0) {
                    bool found = true;
                    if (*(pathptr + keylen) == '{') {
                        int pathvaluelen = keylen + 1;
                        while (*(pathptr + pathvaluelen) && *(pathptr + pathvaluelen) != '}') {
                            pathvaluelen++;
                        }
                        if (valuelen == pathvaluelen - (keylen + 1) &&
                            std::strncmp(valuestr, pathptr + keylen + 1, static_cast<size_t>(valuelen)) == 0) {
                            pathptr += valuelen + 2;
                        } else {
                            found = false;
                        }
                    }

                    if (found) {
                        pathptr += keylen;
                        pathdepth = depth;

                        if (*pathptr == '\0') {
                            *val = valuestr;
                            *len = valuelen;
                            return true;
                        }
                    }
                }

                depth = 0;
                keylen = 0;
                valuelen = 0;
            }
            state = YamlState::Newline;
            break;

        default:
            if (state == YamlState::Space || state == YamlState::Newline) {
                state = YamlState::Key;
                keystr = data;
                keylen = 0;
            } else if (state == YamlState::KeySep) {
                state = YamlState::Value;
                valuestr = data;
                valuelen = 0;
            }
            if (state == YamlState::Key) {
                keylen++;
            }
            if (state == YamlState::Value) {
                valuelen++;
            }
            break;
        }

        data++;
    }

    return false;
}
