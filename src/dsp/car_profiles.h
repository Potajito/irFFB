#pragma once

#include <array>
#include <string_view>

namespace irffb {

struct UndersteerCoefs
{
    const char* car;
    float yaw_rate_mult;
    float lat_accel_div;
};

// Per-car understeer coefficients ported from original irFFB (59 cars).
inline constexpr std::array<UndersteerCoefs, 59> kUndersteerCoefs = {{
    { "astonmartin dbr9",          46.0f, 78.0f  },
    { "amvantagegt4",              40.0f, 70.0f  },
    { "audi90gto",                 40.0f, 70.0f  },
    { "audir18",                   38.0f, 110.0f },
    { "audirs3lms",                40.0f, 70.0f  },
    { "audir8gt3",                 52.0f, 78.0f  },
    { "bmwm8gte",                  46.0f, 78.0f  },
    { "bmwm4gt4",                  40.0f, 70.0f  },
    { "bmwz4gt3",                  54.0f, 80.0f  },
    { "bmwm4gt3",                  37.5f, 82.0f  },
    { "c6r",                       40.5f, 82.0f  },
    { "c8rvettegte",               48.0f, 78.0f  },
    { "dallaraf3",                 38.0f, 102.0f },
    { "dallarair18",               44.0f, 110.0f },
    { "dallarap217",               44.0f, 110.0f },
    { "ferrari488gt3",             52.0f, 78.0f  },
    { "ferrarievogt3",             54.0f, 80.0f  },
    { "ferrari488gte",             44.0f, 82.0f  },
    { "fordgt gt3",                52.0f, 78.0f  },
    { "formulair04",               40.0f, 100.0f },
    { "formulamazda",              34.5f, 96.0f  },
    { "formularenault20",          38.5f, 100.0f },
    { "formularenault35",          44.0f, 110.0f },
    { "formulavee",                23.0f, 68.0f  },
    { "fr500s",                    40.0f, 70.0f  },
    { "hondacivictyper",           40.0f, 70.0f  },
    { "hpdarx01c",                 44.0f, 110.0f },
    { "hyundaielantracn7",         40.0f, 70.0f  },
    { "hyundaivelostern",          40.0f, 70.0f  },
    { "indypropm18",               34.5f, 100.0f },
    { "lamborghinievogt3",         52.0f, 78.0f  },
    { "lotus49",                   23.8f, 70.0f  },
    { "lotus79",                   27.8f, 104.0f },
    { "mclaren570sgt4",            40.0f, 70.0f  },
    { "mclarenmp4",                52.0f, 78.0f  },
    { "mclarenmp430",              38.0f, 110.0f },
    { "mercedesamggt3",            37.5f, 82.0f  },
    { "mercedesamgevogt3",         40.5f, 84.0f  },
    { "mercedesamggt4",            40.0f, 70.0f  },
    { "mercedesw12",               48.0f, 120.0f },
    { "mx5 mx52016",               36.0f, 96.0f  },
    { "nissangtpzxt",              44.0f, 110.0f },
    { "porsche718gt4",             40.0f, 70.0f  },
    { "porsche911cup",             46.0f, 88.0f  },
    { "porsche992cup",             48.0f, 90.0f  },
    { "porsche911rgt3",            52.0f, 80.0f  },
    { "porsche919",                38.0f, 110.0f },
    { "porsche991rsr",             42.0f, 72.0f  },
    { "radical sr8",               40.0f, 100.0f },
    { "radicalsr10",               44.0f, 110.0f },
    { "rt2000",                    25.0f, 86.0f  },
    { "rufrt12r track",            46.0f, 88.0f  },
    { "specracer",                 25.0f, 86.0f  },
    { "stockcarbrasil corolla",    40.0f, 70.0f  },
    { "stockcarbrasil cruze",      40.0f, 70.0f  },
    { "usf2000usf17",              34.5f, 96.0f  },
    { "v8supercars fordmustanggt", 52.0f, 78.0f  },
    { "v8supercars holden2019",    52.0f, 78.0f  },
    { "williamsfw31",              38.0f, 110.0f }
}};

inline const UndersteerCoefs* findUndersteerCoefs(std::string_view car) noexcept
{
    for (const auto& entry : kUndersteerCoefs) {
        if (car == entry.car) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace irffb
