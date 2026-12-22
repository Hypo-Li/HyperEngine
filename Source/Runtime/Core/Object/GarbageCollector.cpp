#include "GarbageCollector.h"
#include "Object.h"

#include <cassert>
#include <algorithm>
#include <chrono>
#include <utility>

namespace hyp
{
    namespace
    {
        // 所有 GarbageCollector 实例共享同一套对象标记状态，必须在主线程安全点顺序使用。
        uint64_t gGlobalMarkEpoch = 0;
        bool gMarkInProgress = false;
    }

    size_t GarbageCollector::addRetirementObserver(RetirementObserver observer)
    {
        const size_t id = mNextObserverId++;
        mRetirementObservers.emplace(id, std::move(observer));
        return id;
    }

    void GarbageCollector::removeRetirementObserver(size_t id)
    {
        mRetirementObservers.erase(id);
    }

    void GarbageCollector::registerPreRetirementCallback(Class* clazz, PreRetirementCallback callback)
    {
        if (clazz)
            mPreRetirementCallbacks.insert_or_assign(clazz, std::move(callback));
    }

    bool GarbageCollector::collectGarbage(bool immediateSweep, bool collectDefaultObjectRoots)
    {
        if (!mPhysicalReclamationEnabled || mGuardCount || gMarkInProgress || mSweeping || mCollecting ||
            (mState == State::Sweeping && !immediateSweep))
            return false;
        mCollecting = true;
        const auto collectStart = std::chrono::steady_clock::now();
        struct CollectReset
        {
            bool& collecting;
            ~CollectReset() { collecting = false; }
        } reset{ mCollecting };

        struct DefaultRootsReset
        {
            bool& value;
            bool previous;
            ~DefaultRootsReset() { value = previous; }
        } rootsReset{ mCollectDefaultObjectRoots, mCollectDefaultObjectRoots };
        mCollectDefaultObjectRoots = collectDefaultObjectRoots;

        mLastSweepDurationMs = 0.0;
        if (immediateSweep)
        {
            const auto sweepStart = std::chrono::steady_clock::now();
            while (!mPendingSweep.empty())
            {
                Object* object = mPendingSweep.back();
                mPendingSweep.pop_back();
                destroyObject(object);
            }
            mLastSweepDurationMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - sweepStart).count();
            mState = State::Idle;
        }

        auto dead = collectUnreachablePreview();
        GCMarkStats accumulatedStats = mLastMarkStats;
        std::vector<ObjectHandle> handles;
        handles.reserve(dead.size());
        for (Object* object : dead)
            handles.push_back(object->getHandle());
        bool callbacksRun = false;
        for (const ObjectHandle& handle : handles)
        {
            Object* object = handle.clazz->resolve(handle);
            if (!object)
                continue;
            for (Class* clazz = object->getClass(); clazz; clazz = clazz->getBaseClass())
            {
                auto it = mPreRetirementCallbacks.find(clazz);
                if (it != mPreRetirementCallbacks.end())
                {
                    callbacksRun = it->second(object) || callbacksRun;
                    break;
                }
            }
        }
        if (callbacksRun)
        {
            dead = collectUnreachablePreview();
            mLastMarkStats.prepareMs += accumulatedStats.prepareMs;
            mLastMarkStats.traceMs += accumulatedStats.traceMs;
            mLastMarkStats.collectUnreachableMs += accumulatedStats.collectUnreachableMs;
            mLastMarkStats.totalMs += accumulatedStats.totalMs;
            mLastMarkStats.markPassCount += accumulatedStats.markPassCount;
        }

        std::erase_if(dead, [](Object* object)
        {
            return enumHasAnyFlags(object->getFlags(), ObjectFlags::Default_Object);
        });
        for (Object* object : dead)
        {
            if (!enumHasAnyFlags(object->mFlags, ObjectFlags::Retired))
            {
                enumAddFlags(object->mFlags, ObjectFlags::Retired);
                object->getClass()->unregisterGuid(object->getGuid(), object);
                recordRetirement();
            }
        }
        for (Object* object : dead)
            for (const auto& [id, observer] : mRetirementObservers)
                observer(object);
        for (Object* object : dead)
            object->invokePreDestroy();

        mLastCollectedCount = dead.size();
        const auto sweepStart = std::chrono::steady_clock::now();
        for (Object* object : dead)
        {
            object->detachFromOwner();

            if (immediateSweep)
                destroyObject(object);
            else
                mPendingSweep.push_back(object);
        }
        if (immediateSweep)
            mLastSweepDurationMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - sweepStart).count();
        mState = mPendingSweep.empty() ? State::Idle : State::Sweeping;
        mPressure.allocations = 0;
        mPressure.chunks = 0;
        mPressure.retired = 0;
        mElapsedSeconds = 0.0f;
        mLastCollectDurationMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - collectStart).count();
        return true;
    }

    void GarbageCollector::tickSweep()
    {
        if (!mPhysicalReclamationEnabled || mGuardCount || gMarkInProgress || mSweeping || mState != State::Sweeping)
            return;
        mSweeping = true;
        struct SweepReset
        {
            bool& sweeping;
            ~SweepReset() { sweeping = false; }
        } reset{ mSweeping };
        const auto start = std::chrono::steady_clock::now();
        size_t count = 0;
        while (!mPendingSweep.empty() && count < mSettings.sweepMaxCount && mSettings.sweepBudgetMs > 0.0)
        {
            const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (elapsed >= mSettings.sweepBudgetMs)
                break;
            Object* object = mPendingSweep.back();
            mPendingSweep.pop_back();
            destroyObject(object);
            ++count;
        }
        if (mPendingSweep.empty())
            mState = State::Idle;
        mLastSweepDurationMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    void GarbageCollector::tick(float deltaSeconds)
    {
        if (deltaSeconds > 0.0f)
            mElapsedSeconds += deltaSeconds;
        tickSweep();
        const bool interval = mSettings.triggerIntervalSeconds > 0 && mElapsedSeconds >= mSettings.triggerIntervalSeconds;
        const bool pressure = (mSettings.allocationThreshold && mPressure.allocations >= mSettings.allocationThreshold) ||
            (mSettings.chunkThreshold && mPressure.chunks >= mSettings.chunkThreshold) ||
            (mSettings.retiredCountThreshold && mPressure.retired >= mSettings.retiredCountThreshold);
        if (mAutomaticCollectionEnabled && (interval || pressure) && collectGarbage())
            mElapsedSeconds = 0.0f;
    }

    GarbageCollector& GarbageCollector::get()
    {
        static GarbageCollector collector;
        return collector;
    }

    void GarbageCollector::addRoot(Object* object)
    {
        if (object)
            ++mRoots[object];
    }

    void GarbageCollector::removeRoot(Object* object)
    {
        if (!object)
            return;
        auto it = mRoots.find(object);
        assert(it != mRoots.end());
        if (it != mRoots.end() && --it->second == 0)
            mRoots.erase(it);
    }

    void GarbageCollector::addRootCollector(RootCollector collector)
    {
        mRootCollectors.push_back(std::move(collector));
    }

    bool GarbageCollector::markReachable()
    {
        // 前提：必须在主线程安全点调用，期间不能有对象构造/析构或并发修改反射属性与 mFlags。
        if (mGuardCount || gMarkInProgress)
            return false;
        gMarkInProgress = true;
        struct MarkingReset
        {
            bool& marking;
            ~MarkingReset() { marking = false; }
        } reset{ gMarkInProgress };

        const auto markStart = std::chrono::steady_clock::now();
        GCMarkStats stats;
        stats.markPassCount = 1;
        mMarkQueue.clear();

        uint64_t nextEpoch = ++gGlobalMarkEpoch;
        if (static_cast<uint32_t>(nextEpoch) == 0)
        {
            // 低 32 位即将复用：重置所有活跃普通对象和 CDO 的标记轮次，随后跳过 0。
            for (Class* clazz : Reflection::getClasses())
            {
                if (clazz->getActiveObjectCount() > 0)
                    clazz->clearGCMarks();
                if (Object* cdo = const_cast<Object*>(clazz->getDefaultObject()))
                    cdo->mGCMarkEpoch = 0;
            }
            nextEpoch = ++gGlobalMarkEpoch;
        }
        const uint32_t epoch = static_cast<uint32_t>(nextEpoch);
        const auto prepareEnd = std::chrono::steady_clock::now();
        stats.prepareMs = std::chrono::duration<double, std::milli>(prepareEnd - markStart).count();

        class GCReferenceVisitor final : public ObjectReferenceVisitor
        {
        public:
            GCReferenceVisitor(std::vector<Object*>& pending, uint32_t epoch, GCMarkStats& stats) noexcept
                : mPending(pending), mEpoch(epoch), mStats(stats) {}

            void visit(Object* object) override
            {
                if (!object ||
                    enumHasAnyFlags(object->mFlags, ObjectFlags::Retired) ||
                    object->mGCMarkEpoch == mEpoch)
                    return;

                object->mGCMarkEpoch = mEpoch;
                if (enumHasAnyFlags(object->mFlags, ObjectFlags::Default_Object))
                    ++mStats.markedDefaultObjects;
                else
                    ++mStats.markedOrdinaryObjects;

                mPending.push_back(object);
            }

        private:
            std::vector<Object*>& mPending;
            uint32_t mEpoch;
            GCMarkStats& mStats;
        };

        GCReferenceVisitor visit(mMarkQueue, epoch, stats);
        for (const auto& [object, count] : mRoots)
            visit.visit(object);
        for (const RootCollector& collector : mRootCollectors)
            collector(visit);

        // 首次解析属性可能追加 Class。按索引处理 CDO，并在队列清空后补处理新增的根。
        const auto& classes = Reflection::getClasses();
        size_t nextDefaultRootIndex = 0;
        size_t readIndex = 0;
        do
        {
            if (mCollectDefaultObjectRoots)
            {
                while (nextDefaultRootIndex < classes.size())
                {
                    Class* clazz = classes[nextDefaultRootIndex++];
                    visit.visit(const_cast<Object*>(clazz->getDefaultObject()));
                }
            }
            while (readIndex < mMarkQueue.size())
            {
                const size_t endIndex = mMarkQueue.size();
                while (readIndex < endIndex)
                {
                    Object* object = mMarkQueue[readIndex++];
                    object->visitObjectReferences(visit);
                }
            }
        }
        while (mCollectDefaultObjectRoots && nextDefaultRootIndex < classes.size());

        mMarkQueue.clear();
        const auto markEnd = std::chrono::steady_clock::now();
        stats.traceMs = std::chrono::duration<double, std::milli>(markEnd - prepareEnd).count();
        stats.totalMs = std::chrono::duration<double, std::milli>(markEnd - markStart).count();
        mCurrentMarkEpoch = nextEpoch;
        mLastMarkStats = stats;
        return true;
    }

    std::vector<Object*> GarbageCollector::collectUnreachablePreview()
    {
        std::vector<Object*> result;
        if (!markReachable())
            return result;

        const auto collectStart = std::chrono::steady_clock::now();
        size_t activeOrdinaryObjects = 0;
        const auto& classes = Reflection::getClasses();
        for (Class* clazz : classes)
            activeOrdinaryObjects += clazz->getActiveObjectCount();
        mLastMarkStats.activeOrdinaryObjects = activeOrdinaryObjects;
        mLastMarkStats.poolScanChecked = true;

        if (mLastMarkStats.markedOrdinaryObjects == activeOrdinaryObjects)
        {
            mLastMarkStats.skippedPoolScan = true;
            mLastMarkStats.scannedPoolCapacity = 0;
        }
        else
        {
            mLastMarkStats.skippedPoolScan = false;
            if (mLastMarkStats.markedOrdinaryObjects < activeOrdinaryObjects)
                result.reserve(activeOrdinaryObjects - mLastMarkStats.markedOrdinaryObjects);
            const uint32_t epoch = static_cast<uint32_t>(mCurrentMarkEpoch);
            // CDO 不在 ObjectMemoryPool 内，因此这里只收集池内未标记的普通实例。
            for (Class* clazz : classes)
            {
                if (clazz->getActiveObjectCount() == 0)
                    continue;
                mLastMarkStats.scannedPoolCapacity += clazz->getPoolCapacity();
                clazz->collectUnmarkedActive(result, epoch);
            }
        }

        const auto collectEnd = std::chrono::steady_clock::now();
        mLastMarkStats.collectUnreachableMs = std::chrono::duration<double, std::milli>(collectEnd - collectStart).count();
        mLastMarkStats.totalMs += mLastMarkStats.collectUnreachableMs;
        return result;
    }

    bool GarbageCollector::isMarked(const Object* object) const noexcept
    {
        return object &&
            mCurrentMarkEpoch != 0 &&
            mCurrentMarkEpoch == gGlobalMarkEpoch &&
            object->mGCMarkEpoch == static_cast<uint32_t>(mCurrentMarkEpoch);
    }
}
