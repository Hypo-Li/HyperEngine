#include "Asset.h"
#include "AssetManager.h"
#include "../Serialization/Serializer.h"
#include "../Serialization/BinarySaver.h"
#include "../Serialization/BinaryLoader.h"
#include "../Serialization/JsonSaver.h"
#include "../Common/WorkerThreadPool.h"
#include <Core/Common/LogSystem.h>
#include <cassert>
#include <chrono>
#include <cstring>
#include <unordered_map>
#include <fstream>
#include <future>
#include <thread>

namespace hyp
{
    struct Asset::AsyncLoadState
    {
        std::atomic<bool> cancelled{ false };
        std::atomic<bool> committed{ false };
        std::future<std::optional<BinaryLoader>> future;
    };

    void AssetHeader::appendBytes(std::vector<uint8_t>& output, const void* data, size_t size)
    {
        const uint8_t* bytes = static_cast<const uint8_t*>(data);
        output.insert(output.end(), bytes, bytes + size);
    }

    void AssetHeader::appendString(std::vector<uint8_t>& output, std::string_view str)
    {
        uint32_t length = static_cast<uint32_t>(str.size());
        appendBytes(output, &length, sizeof(length));
        appendBytes(output, str.data(), length);
    }

    void AssetHeader::readBytes(std::span<const uint8_t> data, size_t& cursor, void* dst, size_t size)
    {
        assert(cursor + size <= data.size());
        std::memcpy(dst, data.data() + cursor, size);
        cursor += size;
    }

    std::string AssetHeader::readString(std::span<const uint8_t> data, size_t& cursor)
    {
        uint32_t length = 0;
        readBytes(data, cursor, &length, sizeof(length));
        std::string str(length, '\0');
        if (length > 0)
            readBytes(data, cursor, str.data(), length);
        return str;
    }

    uint32_t AssetHeader::peekByteLength(std::span<const uint8_t> prefix)
    {
        size_t cursor = 0;
        uint32_t magic = 0;
        readBytes(prefix, cursor, &magic, sizeof(magic));
        assert(magic == kMagic);

        uint32_t version = 0;
        readBytes(prefix, cursor, &version, sizeof(version));
        assert(version == kVersion);

        uint32_t headerByteLength = 0;
        readBytes(prefix, cursor, &headerByteLength, sizeof(headerByteLength));
        return headerByteLength;
    }

    std::vector<uint8_t> AssetHeader::pack() const
    {
        // 去重建池:class name 走 hstring 池,path 走 string 池
        std::vector<HString> hstringPool;
        std::unordered_map<HString, uint32_t> hstringIndexMap;
        auto internHString = [&](HString value) -> uint32_t
        {
            auto it = hstringIndexMap.find(value);
            if (it != hstringIndexMap.end())
                return it->second;
            uint32_t index = static_cast<uint32_t>(hstringPool.size());
            hstringIndexMap.emplace(value, index);
            hstringPool.push_back(value);
            return index;
        };

        std::vector<std::string> stringPool;
        std::unordered_map<std::string, uint32_t> stringIndexMap;
        auto internString = [&](const std::string& value) -> uint32_t
        {
            auto it = stringIndexMap.find(value);
            if (it != stringIndexMap.end())
                return it->second;
            uint32_t index = static_cast<uint32_t>(stringPool.size());
            stringIndexMap.emplace(value, index);
            stringPool.push_back(value);
            return index;
        };

        assert(!exports.empty() && "exports[0] must be the root object");

        std::vector<uint32_t> importClassNameIndices(imports.size());
        std::vector<uint32_t> importPathIndices(imports.size());
        for (size_t i = 0; i < imports.size(); ++i)
        {
            importClassNameIndices[i] = internHString(imports[i].className);
            importPathIndices[i] = internString(imports[i].assetPath);
        }

        // export 的 className 和 import/root 共用同一个 hstring 池——
        // 同一个 Class 在一棵树里出现很多次是常态(比如一堆 Transform),
        // 池天然去重,不会因为 export 数量多就重复存很多份同样的字符串
        std::vector<uint32_t> exportClassNameIndices(exports.size());
        for (size_t i = 0; i < exports.size(); ++i)
            exportClassNameIndices[i] = internHString(exports[i].className);

        // 先把 magic/version/headerByteLength 之后的内容拼好,
        // 这样才能知道 headerByteLength 该填多少
        std::vector<uint8_t> body;

        uint32_t hstringPoolCount = static_cast<uint32_t>(hstringPool.size());
        appendBytes(body, &hstringPoolCount, sizeof(hstringPoolCount));
        for (const HString& str : hstringPool)
            appendString(body, str.toStringView());

        uint32_t stringPoolCount = static_cast<uint32_t>(stringPool.size());
        appendBytes(body, &stringPoolCount, sizeof(stringPoolCount));
        for (const std::string& str : stringPool)
            appendString(body, str);

        uint32_t importCount = static_cast<uint32_t>(imports.size());
        appendBytes(body, &importCount, sizeof(importCount));
        for (size_t i = 0; i < imports.size(); ++i)
        {
            appendBytes(body, &imports[i].guid, sizeof(Guid));
            appendBytes(body, &importClassNameIndices[i], sizeof(uint32_t));
            appendBytes(body, &importPathIndices[i], sizeof(uint32_t));
        }

        uint32_t exportCount = static_cast<uint32_t>(exports.size());
        appendBytes(body, &exportCount, sizeof(exportCount));
        for (size_t i = 0; i < exports.size(); ++i)
        {
            appendBytes(body, &exports[i].guid, sizeof(Guid));
            appendBytes(body, &exportClassNameIndices[i], sizeof(uint32_t));
            appendBytes(body, &exports[i].ownerId, sizeof(int32_t));
        }

        std::vector<uint8_t> output;
        uint32_t magic = kMagic;
        uint32_t version = kVersion;
        uint32_t headerByteLength = static_cast<uint32_t>(
            sizeof(magic) + sizeof(version) + sizeof(headerByteLength) + sizeof(bodyByteLength) + body.size());
        appendBytes(output, &magic, sizeof(magic));
        appendBytes(output, &version, sizeof(version));
        appendBytes(output, &headerByteLength, sizeof(headerByteLength));
        appendBytes(output, &bodyByteLength, sizeof(bodyByteLength));
        output.insert(output.end(), body.begin(), body.end());

        return output;
    }

    AssetHeader AssetHeader::unpack(std::span<const uint8_t> data)
    {
        size_t cursor = 0;

        uint32_t magic = 0;
        readBytes(data, cursor, &magic, sizeof(magic));
        assert(magic == kMagic);

        uint32_t version = 0;
        readBytes(data, cursor, &version, sizeof(version));
        assert(version == kVersion);

        uint32_t headerByteLength = 0;
        readBytes(data, cursor, &headerByteLength, sizeof(headerByteLength));
        assert(headerByteLength == data.size());

        uint64_t bodyByteLength = 0;
        readBytes(data, cursor, &bodyByteLength, sizeof(bodyByteLength));

        uint32_t hstringPoolCount = 0;
        readBytes(data, cursor, &hstringPoolCount, sizeof(hstringPoolCount));
        std::vector<HString> hstringPool(hstringPoolCount);
        for (uint32_t i = 0; i < hstringPoolCount; ++i)
            hstringPool[i] = HString(readString(data, cursor));

        uint32_t stringPoolCount = 0;
        readBytes(data, cursor, &stringPoolCount, sizeof(stringPoolCount));
        std::vector<std::string> stringPool(stringPoolCount);
        for (uint32_t i = 0; i < stringPoolCount; ++i)
            stringPool[i] = readString(data, cursor);

        AssetHeader header;
        header.headerByteLength = headerByteLength;
        header.bodyByteLength = bodyByteLength;

        uint32_t importCount = 0;
        readBytes(data, cursor, &importCount, sizeof(importCount));
        header.imports.resize(importCount);
        for (uint32_t i = 0; i < importCount; ++i)
        {
            AssetImportEntry& entry = header.imports[i];
            readBytes(data, cursor, &entry.guid, sizeof(entry.guid));

            uint32_t classNameIndex = 0;
            readBytes(data, cursor, &classNameIndex, sizeof(classNameIndex));
            assert(classNameIndex < hstringPool.size());
            entry.className = hstringPool[classNameIndex];

            uint32_t pathIndex = 0;
            readBytes(data, cursor, &pathIndex, sizeof(pathIndex));
            assert(pathIndex < stringPool.size());
            entry.assetPath = stringPool[pathIndex];
        }

        uint32_t exportCount = 0;
        readBytes(data, cursor, &exportCount, sizeof(exportCount));
        header.exports.resize(exportCount);
        for (uint32_t i = 0; i < exportCount; ++i)
        {
            AssetExportEntry& entry = header.exports[i];
            readBytes(data, cursor, &entry.guid, sizeof(entry.guid));

            uint32_t classNameIndex = 0;
            readBytes(data, cursor, &classNameIndex, sizeof(classNameIndex));
            assert(classNameIndex < hstringPool.size());
            entry.className = hstringPool[classNameIndex];

            readBytes(data, cursor, &entry.ownerId, sizeof(entry.ownerId));
        }

        assert(!header.exports.empty() && "exports[0] must be the root object");

        return header;
    }

    Asset::Asset(AssetManager& assetManager, const std::string& path, Object* rootObject) :
        mAssetManager(assetManager),
        mPath(path),
        mRootObject(rootObject)
    {
        if (rootObject)
        {
            mRootGuid = rootObject->getGuid();
            mRootClass = rootObject->getClass();
            mState.store(AssetState::Loaded, std::memory_order_release);
        }
        mPhysicalPath = assetManager.convertAssetPathToPhysicalPath(mPath);
        refreshNameFromPath();
    }

    void Asset::refreshNameFromPath()
    {
        // mPath 到 mName 中间会经过 std::string -> std::string_view -> HString 两次隐式
        // 用户自定义转换, 编译器不允许链式做两次——显式包一层 string_view 断开链路。
        size_t slash = mPath.find_last_of('/');
        std::string_view nameView = slash == std::string::npos
            ? std::string_view(mPath)
            : std::string_view(mPath).substr(slash + 1);
        mName = HString(nameView);
    }

    void Asset::initializeFromHeader(const AssetHeader& header)
    {
        // exports[0] 恒为 root(SerializeContext 的注册算法保证的),
        // 不需要 header 里单独存一份 rootGuid/rootClassName
        assert(!header.exports.empty());
        mRootGuid = header.exports[0].guid;
        mRootClass = Reflection::getClass(header.exports[0].className);
        mHeaderByteLength = header.headerByteLength;
        mBodyByteLength = header.bodyByteLength;

        mImportEntries = header.imports;
        mExportEntries = header.exports;
    }

    void Asset::addReferences(std::span<const AssetImportEntry> entries)
    {
        for (const AssetImportEntry& entry : entries)
        {
            if (Asset* target = mAssetManager.getAsset(entry.guid))
                ++target->mReferencedByCount;
        }
    }

    void Asset::removeReferences(std::span<const AssetImportEntry> entries)
    {
        for (const AssetImportEntry& entry : entries)
        {
            Asset* target = mAssetManager.getAsset(entry.guid);
            if (target && target->mReferencedByCount > 0)
                --target->mReferencedByCount;
        }
    }

    Asset::~Asset()
    {
        if (mAsyncState)
        {
            mAsyncState->cancelled.store(true, std::memory_order_release);
            mAsyncState.reset();
        }
    }

    std::optional<BinaryLoader> Asset::readBinaryBody(
        const std::filesystem::path& physicalPath,
        uint32_t headerByteLength,
        uint64_t bodyByteLength)
    {
        std::ifstream file(physicalPath, std::ios::binary);
        if (!file.is_open())
            return std::nullopt;

        std::vector<uint8_t> bodyData(bodyByteLength);
        file.seekg(headerByteLength, std::ios::beg);
        file.read(reinterpret_cast<char*>(bodyData.data()), bodyByteLength);
        if (!file)
            return std::nullopt;

        BinaryLoader loader;
        loader.unpack(bodyData);
        return loader;
    }

    void Asset::commitLoadedBody(BinaryLoader& loader)
    {
        BulkDataSource bulkDataSource;
        bulkDataSource.physicalPath = mPhysicalPath;
        bulkDataSource.bulkSectionOffset = static_cast<uint64_t>(mHeaderByteLength) + mBodyByteLength;

        SerializeContext context(true, mRootGuid);
        context.setImportEntries(mImportEntries);
        context.setExportEntries(mExportEntries);
        context.setBulkDataSource(std::move(bulkDataSource));

        // SerializeContext 不认识 AssetManager, import 表里每一个 guid 该解析成哪个活对象
        // 都得由我们自己喂进去——这里全是真正的外部 Asset 引用(root 是这个资产自己, import
        // 表里出现的天然就是别的资产), 直接用 AssetManager 按 guid 找到对应 Asset 再触发
        // (按需)加载它的根对象即可。引用的资产文件如果已经不在了(被删/被移出这两个目录),
        // 查不到就注册一个 nullptr, 让这个引用退化成空引用, 不能假设它一定还在、断言崩掉。
        for (const AssetImportEntry& importEntry : mImportEntries)
        {
            Asset* asset = mAssetManager.getAsset(importEntry.guid);
            if (!asset)
                LOG_WARN("Asset {}: referenced asset {} no longer exists, reference will be empty", mPath, importEntry.guid.toString());
            context.registerKnownObject(importEntry.guid, asset ? asset->getOrLoadRootObject() : nullptr);
        }

        Serializer serializer(loader, context);
        Object* rootObject = nullptr;
        serializer.serializeObject(rootObject);
        mRootObject = rootObject;
        mRootHandoff = std::make_unique<GCScopeRoot>(GarbageCollector::get(), rootObject);
        mState.store(AssetState::Loaded, std::memory_order_release);
    }

    void Asset::load()
    {
        AssetState expected = AssetState::Unloaded;
        if (!mState.compare_exchange_strong(expected, AssetState::Loading))
        {
            if (expected == AssetState::Loaded)
                return;

            // 正在异步 Loading 时由当前线程等待纯 I/O + 解包完成，先确保依赖就绪再接管提交
            if (mAsyncState)
            {
                mAsyncState->future.wait();
                for (const AssetImportEntry& importEntry : mImportEntries)
                {
                    if (Asset* dep = mAssetManager.getAsset(importEntry.guid))
                        dep->getOrLoadRootObject();
                }

                if (!mAsyncState->committed.exchange(true, std::memory_order_acq_rel))
                {
                    std::optional<BinaryLoader> loader = mAsyncState->future.get();
                    if (loader.has_value())
                        commitLoadedBody(*loader);
                    else
                        mState.store(AssetState::Unloaded, std::memory_order_release);
                }
                mAsyncState.reset();
                return;
            }

            while (mState.load(std::memory_order_acquire) == AssetState::Loading)
            {
                std::this_thread::yield();
            }
            return;
        }

        std::optional<BinaryLoader> loader = readBinaryBody(mPhysicalPath, mHeaderByteLength, mBodyByteLength);
        if (!loader.has_value())
        {
            mState.store(AssetState::Unloaded, std::memory_order_release);
            return;
        }

        commitLoadedBody(*loader);
    }

    void Asset::startAsyncLoad(WorkerThreadPool& threadPool)
    {
        AssetState expected = AssetState::Unloaded;
        if (!mState.compare_exchange_strong(expected, AssetState::Loading))
            return;

        auto asyncState = std::make_shared<AsyncLoadState>();
        std::filesystem::path physicalPath = mPhysicalPath;
        uint32_t headerByteLength = mHeaderByteLength;
        uint64_t bodyByteLength = mBodyByteLength;

        std::future<std::optional<BinaryLoader>> future = threadPool.submit(
            [asyncState, physicalPath = std::move(physicalPath), headerByteLength, bodyByteLength]() -> std::optional<BinaryLoader> {
                if (asyncState->cancelled.load(std::memory_order_acquire))
                    return std::nullopt;
                return readBinaryBody(physicalPath, headerByteLength, bodyByteLength);
            }
        );

        if (!future.valid())
        {
            mState.store(AssetState::Unloaded, std::memory_order_release);
            return;
        }

        asyncState->future = std::move(future);
        mAsyncState = std::move(asyncState);
    }

    bool Asset::pollAsync()
    {
        AssetState state = mState.load(std::memory_order_acquire);
        if (state == AssetState::Loaded)
            return true;
        if (state != AssetState::Loading || !mAsyncState)
            return false;

        if (mAsyncState->future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return false;

        if (!mAsyncState->committed.exchange(true, std::memory_order_acq_rel))
        {
            std::optional<BinaryLoader> loader = mAsyncState->future.get();
            if (loader.has_value())
                commitLoadedBody(*loader);
            else
                mState.store(AssetState::Unloaded, std::memory_order_release);
        }
        mAsyncState.reset();
        return mState.load(std::memory_order_acquire) == AssetState::Loaded;
    }

    void Asset::cancelAsyncLoad()
    {
        if (mState.load(std::memory_order_acquire) != AssetState::Loading || !mAsyncState)
            return;
        mAsyncState->cancelled.store(true, std::memory_order_release);
        mAsyncState.reset();
        mState.store(AssetState::Unloaded, std::memory_order_release);
    }

    void Asset::setRootObject(Object* rootObject)
    {
        assert(mState.load(std::memory_order_acquire) == AssetState::Unloaded);
        assert(rootObject->getGuid() == mRootGuid && rootObject->getClass() == mRootClass);
        mRootObject = rootObject;
        mState.store(AssetState::Loaded, std::memory_order_release);
    }

    void Asset::forceUnload()
    {
        assert(mState.load(std::memory_order_acquire) == AssetState::Loaded);
        mRootHandoff.reset();
        mRootObject = nullptr;
        mState.store(AssetState::Unloaded, std::memory_order_release);
    }

    bool Asset::tryUnload()
    {
        AssetState state = mState.load(std::memory_order_acquire);
        if (state == AssetState::Unloaded)
            return true;
        if (state != AssetState::Loaded)
            return false; // Loading 中途不能卸

        if (!GarbageCollector::get().collectGarbage(true))
            return false;
        return mState.load(std::memory_order_acquire) == AssetState::Unloaded;
    }

    void Asset::fillImportAssetPaths(std::span<AssetImportEntry> importEntries) const
    {
        for (AssetImportEntry& importEntry : importEntries)
        {
            Asset* asset = mAssetManager.getAsset(importEntry.guid);
            assert(asset);
            importEntry.assetPath = asset->getPath();
        }
    }

    std::string Asset::serializeToJson(Object* root)
    {
        SerializeContext context(false, mRootGuid);
        JsonSaver saver;
        Serializer serializer(saver, context);
        serializer.serializeObject(root);

        std::vector<AssetImportEntry> importEntries = context.getImportEntries();
        fillImportAssetPaths(importEntries);
        std::string json = saver.pack(context.getExportEntries(), importEntries);
        context.abortBulkDataSaves();
        return json;
    }

    std::string Asset::exportJson()
    {
        if (mState.load(std::memory_order_acquire) == AssetState::Loaded)
            return serializeToJson(mRootObject);

        std::string json;
        {
            Object* root = getOrLoadRootObject();
            if (!root)
                return json;
            json = serializeToJson(root);
        }
        tryUnload();
        return json;
    }

    bool Asset::save()
    {
        if (mState.load(std::memory_order_acquire) != AssetState::Loaded)
            return false;

        // rootGuid/rootClass 是这个资产的固定身份,save 不应该改写它们,
        // 这里只做一致性检查——断言失败说明别的地方出了 bug
        assert(mRootObject->getGuid() == mRootGuid && mRootObject->getClass() == mRootClass);

        SerializeContext context(false, mRootGuid);
        BinarySaver saver;
        Serializer serializer(saver, context);
        Object* rootObject = mRootObject;
        serializer.serializeObject(rootObject);

        std::vector<uint8_t> bodyData = saver.pack();
        const std::vector<uint8_t>& bulkSection = context.getBulkSection();

        // context 只知道 import 引用的 guid, 不知道、也不该知道它们各自对应哪个 Asset 文件——
        // 这里才是真正握着 AssetManager 的地方, 按 guid 查出真实路径填进最终写盘的 import 表。
        std::vector<AssetImportEntry> importEntries = context.getImportEntries();
        fillImportAssetPaths(importEntries);
        std::vector<AssetExportEntry> exportEntries = context.getExportEntries();

        AssetHeader header;
        header.imports = importEntries;
        header.exports = exportEntries;
        header.bodyByteLength = static_cast<uint64_t>(bodyData.size());
        std::vector<uint8_t> headerData = header.pack();

        // 先写临时文件,成功后再原子 rename 过去,避免中途失败写坏原文件。
        // 文件布局是 [Header][Body][BulkSection]。
        std::filesystem::path tempPath = mPhysicalPath;
        tempPath += ".tmp";
        {
            std::ofstream file(tempPath, std::ios::binary);
            if (!file.is_open())
            {
                context.abortBulkDataSaves();
                return false;
            }
            file.write(reinterpret_cast<const char*>(headerData.data()), headerData.size());
            file.write(reinterpret_cast<const char*>(bodyData.data()), bodyData.size());
            file.write(reinterpret_cast<const char*>(bulkSection.data()), bulkSection.size());
            if (!file)
            {
                context.abortBulkDataSaves();
                return false;
            }
        }

        std::error_code ec;
        std::filesystem::rename(tempPath, mPhysicalPath, ec);
        if (ec)
        {
            context.abortBulkDataSaves();
            return false;
        }

        mFileSize = headerData.size() + bodyData.size() + bulkSection.size();
        mHeaderByteLength = static_cast<uint32_t>(headerData.size());
        mBodyByteLength = bodyData.size();

        // 只有确认文件已经真正落盘之后,才把这次实际写入的 (source, offset, size) 落到
        // 每个 BulkData 上——避免 save 失败时,BulkData 记着一个和磁盘上旧文件对不上的偏移。
        BulkDataSource bulkDataSource;
        bulkDataSource.physicalPath = mPhysicalPath;
        bulkDataSource.bulkSectionOffset = headerData.size() + bodyData.size();
        context.commitBulkDataSaves(bulkDataSource);

        // importEntries/exportEntries 都是派生数据,这次遍历发现的结果就是最新的事实,
        // 整体覆盖而不是合并
        removeReferences(mImportEntries);
        mImportEntries = std::move(importEntries);
        addReferences(mImportEntries);
        mExportEntries = std::move(exportEntries);

        mDirty = false;
        return true;
    }
}
