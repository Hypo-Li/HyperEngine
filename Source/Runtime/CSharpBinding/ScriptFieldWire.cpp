#include "ScriptFieldWire.h"

#include <cstring>
#include <string_view>
#include <type_traits>

namespace hyp::cs
{
    namespace
    {
        static_assert(sizeof(float2) == 2 * sizeof(float));
        static_assert(sizeof(float3) == 3 * sizeof(float));
        static_assert(sizeof(float4) == 4 * sizeof(float));
        static_assert(sizeof(double3) == 3 * sizeof(double));

        enum class WireTag : uint8_t
        {
            Bool,
            Int,
            Float,
            Double,
            String,
            Float2,
            Float3,
            Float4,
            Double3,
            Enum,
        };

        class Writer
        {
        public:
            explicit Writer(std::vector<uint8_t>& bytes) noexcept
                : mBytes(bytes)
            {
            }

            void writeRaw(const void* data, size_t size)
            {
                const size_t offset = mBytes.size();
                mBytes.resize(offset + size);
                std::memcpy(mBytes.data() + offset, data, size);
            }

            template <typename T> requires std::is_trivially_copyable_v<T>
            void write(const T& value)
            {
                writeRaw(&value, sizeof(T));
            }

            void writeString(std::string_view text)
            {
                write(static_cast<int32_t>(text.size()));
                writeRaw(text.data(), text.size());
            }

            void writeTag(WireTag tag)
            {
                write(static_cast<uint8_t>(tag));
            }

        private:
            std::vector<uint8_t>& mBytes;
        };

        struct ValueWriter
        {
            Writer& writer;

            void operator()(bool value) const
            {
                writer.writeTag(WireTag::Bool);
                writer.write(static_cast<uint8_t>(value ? 1 : 0));
            }

            void operator()(int32_t value) const
            {
                writer.writeTag(WireTag::Int);
                writer.write(value);
            }

            void operator()(float value) const
            {
                writer.writeTag(WireTag::Float);
                writer.write(value);
            }

            void operator()(double value) const
            {
                writer.writeTag(WireTag::Double);
                writer.write(value);
            }

            void operator()(const std::string& value) const
            {
                writer.writeTag(WireTag::String);
                writer.writeString(value);
            }

            void operator()(const float2& value) const
            {
                writer.writeTag(WireTag::Float2);
                writer.writeRaw(&value, sizeof(value));
            }

            void operator()(const float3& value) const
            {
                writer.writeTag(WireTag::Float3);
                writer.writeRaw(&value, sizeof(value));
            }

            void operator()(const float4& value) const
            {
                writer.writeTag(WireTag::Float4);
                writer.writeRaw(&value, sizeof(value));
            }

            void operator()(const double3& value) const
            {
                writer.writeTag(WireTag::Double3);
                writer.writeRaw(&value, sizeof(value));
            }

            void operator()(const ScriptEnumValue& value) const
            {
                writer.writeTag(WireTag::Enum);
                writer.writeString(value.memberName);
            }
        };
    }

    std::vector<uint8_t> serializeFieldOverrides(std::span<const ScriptFieldOverride> overrides)
    {
        std::vector<uint8_t> bytes;
        Writer writer(bytes);
        writer.write(static_cast<int32_t>(overrides.size()));
        for (const ScriptFieldOverride& entry : overrides)
        {
            writer.writeString(entry.name.toStringView());
            std::visit(ValueWriter{ writer }, entry.value.value);
        }
        return bytes;
    }
}
