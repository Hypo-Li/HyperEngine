#include "VirtualGeometryMetadata.h"

#include <cstring>

namespace hyp::vg
{
    namespace
    {
        class Writer
        {
        public:
            template <typename T>
            void write(const T& value)
            {
                writeBytes(&value, sizeof(T));
            }

            template <typename T>
            void writeArray(const std::vector<T>& values)
            {
                writeBytes(values.data(), values.size() * sizeof(T));
            }

            std::vector<uint8_t> take()
            {
                return std::move(mBytes);
            }

        private:
            void writeBytes(const void* data, size_t size)
            {
                const uint8_t* bytes = static_cast<const uint8_t*>(data);
                mBytes.insert(mBytes.end(), bytes, bytes + size);
            }

            std::vector<uint8_t> mBytes;
        };

        class Reader
        {
        public:
            explicit Reader(std::span<const uint8_t> bytes) : mBytes(bytes) {}

            template <typename T>
            bool read(T& value)
            {
                return readBytes(&value, sizeof(T));
            }

            template <typename T>
            bool readArray(std::vector<T>& values, size_t count)
            {
                if (count > (mBytes.size() - mOffset) / sizeof(T))
                    return false;
                values.resize(count);
                return readBytes(values.data(), count * sizeof(T));
            }

            bool atEnd() const noexcept
            {
                return mOffset == mBytes.size();
            }

        private:
            bool readBytes(void* data, size_t size)
            {
                if (size > mBytes.size() - mOffset)
                    return false;
                if (size > 0)
                    std::memcpy(data, mBytes.data() + mOffset, size);
                mOffset += size;
                return true;
            }

            std::span<const uint8_t> mBytes;
            size_t mOffset = 0;
        };
    }

    std::vector<uint8_t> packMetadata(const PagedGeometry& geometry)
    {
        const MetadataHeader& header = geometry.header;
        Writer writer;
        writer.write(header.boundsOrigin);
        writer.write(header.boundsExtent);
        writer.write(header.boundsRadius);
        writer.write(header.positionPrecision);
        writer.write(header.normalPrecision);
        writer.write(header.tangentPrecision);
        writer.write(header.rootPageCount);
        writer.write(header.pageCount);
        writer.write(header.meshletCount);
        writer.write(header.hierarchyNodeCount);
        writer.write(header.rootNodeIndex);
        writer.write(header.inputTriangleCount);
        writer.write(header.inputVertexCount);
        writer.write(header.dataKey.low);
        writer.write(header.dataKey.high);
        writer.write(header.dataSize);

        writer.write(static_cast<uint32_t>(geometry.pageDependencies.size()));
        writer.write(static_cast<uint64_t>(geometry.rootData.size()));
        writer.writeArray(geometry.pageStates);
        writer.writeArray(geometry.pageDependencies);
        writer.writeArray(geometry.hierarchyNodes);
        writer.writeArray(geometry.rootData);
        return writer.take();
    }

    bool unpackMetadata(std::span<const uint8_t> bytes, PagedGeometry& outGeometry)
    {
        PagedGeometry geometry;
        MetadataHeader& header = geometry.header;
        Reader reader(bytes);

        bool ok = reader.read(header.boundsOrigin)
            && reader.read(header.boundsExtent)
            && reader.read(header.boundsRadius)
            && reader.read(header.positionPrecision)
            && reader.read(header.normalPrecision)
            && reader.read(header.tangentPrecision)
            && reader.read(header.rootPageCount)
            && reader.read(header.pageCount)
            && reader.read(header.meshletCount)
            && reader.read(header.hierarchyNodeCount)
            && reader.read(header.rootNodeIndex)
            && reader.read(header.inputTriangleCount)
            && reader.read(header.inputVertexCount)
            && reader.read(header.dataKey.low)
            && reader.read(header.dataKey.high)
            && reader.read(header.dataSize);
        if (!ok)
            return false;

        uint32_t dependencyCount = 0;
        uint64_t rootDataSize = 0;
        if (!reader.read(dependencyCount) || !reader.read(rootDataSize))
            return false;
        if (rootDataSize > bytes.size())
            return false;

        if (!reader.readArray(geometry.pageStates, header.pageCount)
            || !reader.readArray(geometry.pageDependencies, dependencyCount)
            || !reader.readArray(geometry.hierarchyNodes, header.hierarchyNodeCount)
            || !reader.readArray(geometry.rootData, static_cast<size_t>(rootDataSize))
            || !reader.atEnd())
            return false;

        outGeometry = std::move(geometry);
        return true;
    }
}
