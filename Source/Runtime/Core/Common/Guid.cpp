#include "Guid.h"
#include "../Reflection/Reflection.h"
#include <cassert>
#include <charconv>
#include <cstring>
#ifdef _WIN32
#include <objbase.h>
#undef hyper
#elif defined(__linux__)
#include <uuid/uuid.h>
#endif

namespace hyp
{
    std::string Guid::toString() const
    {
        std::string result(36, '-');
        static constexpr char table[] = { '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F' };
        result[0] = table[(A & 0xF0000000) >> 28];
        result[1] = table[(A & 0x0F000000) >> 24];
        result[2] = table[(A & 0x00F00000) >> 20];
        result[3] = table[(A & 0x000F0000) >> 16];
        result[4] = table[(A & 0x0000F000) >> 12];
        result[5] = table[(A & 0x00000F00) >> 8];
        result[6] = table[(A & 0x000000F0) >> 4];
        result[7] = table[(A & 0x0000000F)];

        result[9] = table[(B & 0xF0000000) >> 28];
        result[10] = table[(B & 0x0F000000) >> 24];
        result[11] = table[(B & 0x00F00000) >> 20];
        result[12] = table[(B & 0x000F0000) >> 16];

        result[14] = table[(B & 0x0000F000) >> 12];
        result[15] = table[(B & 0x00000F00) >> 8];
        result[16] = table[(B & 0x000000F0) >> 4];
        result[17] = table[(B & 0x0000000F)];

        result[19] = table[(C & 0xF0000000) >> 28];
        result[20] = table[(C & 0x0F000000) >> 24];
        result[21] = table[(C & 0x00F00000) >> 20];
        result[22] = table[(C & 0x000F0000) >> 16];

        result[24] = table[(C & 0x0000F000) >> 12];
        result[25] = table[(C & 0x00000F00) >> 8];
        result[26] = table[(C & 0x000000F0) >> 4];
        result[27] = table[(C & 0x0000000F)];
        result[28] = table[(D & 0xF0000000) >> 28];
        result[29] = table[(D & 0x0F000000) >> 24];
        result[30] = table[(D & 0x00F00000) >> 20];
        result[31] = table[(D & 0x000F0000) >> 16];
        result[32] = table[(D & 0x0000F000) >> 12];
        result[33] = table[(D & 0x00000F00) >> 8];
        result[34] = table[(D & 0x000000F0) >> 4];
        result[35] = table[(D & 0x0000000F)];
        return result;
    }

    Guid Guid::fromString(std::string_view string)
    {
        if (string.size() != 36 || string[8] != '-' || string[13] != '-' || string[18] != '-' || string[23] != '-')
            return Guid();

        auto parseHex = [&string](size_t offset, size_t length, uint32_t& outValue)
        {
            const char* begin = string.data() + offset;
            const auto result = std::from_chars(begin, begin + length, outValue, 16);
            return result.ec == std::errc() && result.ptr == begin + length;
        };

        uint32_t a = 0, bHigh = 0, bLow = 0, cHigh = 0, cLow = 0, d = 0;
        if (!parseHex(0, 8, a) || !parseHex(9, 4, bHigh) || !parseHex(14, 4, bLow) ||
            !parseHex(19, 4, cHigh) || !parseHex(24, 4, cLow) || !parseHex(28, 8, d))
            return Guid();

        Guid result;
        result.A = a;
        result.B = (bHigh << 16) | bLow;
        result.C = (cHigh << 16) | cLow;
        result.D = d;
        return result;
    }

    Guid Guid::newGuid()
    {
        Guid result;
#ifdef _WIN32
        static_assert(sizeof(Guid) == sizeof(GUID));
        GUID guid;
        CoCreateGuid(&guid);
        std::memcpy(&result, &guid, sizeof(Guid));
#elif defined(__linux__)
        static_assert(sizeof(Guid) == sizeof(uuid_t));
        uuid_t uuid;
        uuid_generate_random(uuid);
        std::memcpy(&result, &uuid, sizeof(Guid));
#endif
        return result;
    }

    template <> HYP_API Type* Reflection::createType<Guid>()
    {
        auto s = new TStructure<Guid>("Guid");
        s->addProperty("A", &Guid::A);
        s->addProperty("B", &Guid::B);
        s->addProperty("C", &Guid::C);
        s->addProperty("D", &Guid::D);
        return s;
    }
}
