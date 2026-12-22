#pragma once
#include <Core/Common/Api.h>

#include "ObjectDefines.h"
#include <functional>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cstdint>

namespace hyp
{
    class Object;
    class Class;
    class NoGCGuard;

    struct GCSettings
    {
        float triggerIntervalSeconds = 30.0f;
        size_t allocationThreshold = 4096;
        size_t chunkThreshold = 64;
        size_t retiredCountThreshold = 1024;
        double sweepBudgetMs = 0.5;
        size_t sweepMaxCount = 128;
    };

    struct GCPressure
    {
        size_t allocations = 0;
        size_t chunks = 0;
        size_t retired = 0;
    };

    struct GCMarkStats
    {
        double totalMs = 0.0;
        double prepareMs = 0.0;
        double traceMs = 0.0;
        double collectUnreachableMs = 0.0;
        size_t activeOrdinaryObjects = 0;
        size_t markedOrdinaryObjects = 0;
        size_t markedDefaultObjects = 0;
        size_t markPassCount = 0;
        size_t scannedPoolCapacity = 0;
        bool poolScanChecked = false;
        bool skippedPoolScan = false;
    };

    class HYP_API GarbageCollector
    {
        friend class NoGCGuard;
    public:
        static GarbageCollector& get();
        // 调用方须在单线程安全点使用，并保证根和遍历期间的对象有效。
        using Visitor = ObjectReferenceVisitor;
        using RootCollector = std::function<void(Visitor&)>;
        using RetirementObserver = std::function<void(Object*)>;
        using PreRetirementCallback = std::function<bool(Object*)>;
        enum class State { Idle, Sweeping };

        const GCSettings& getSettings() const noexcept { return mSettings; }
        void setSettings(const GCSettings& settings) noexcept { mSettings = settings; }
        State getState() const noexcept { return mState; }
        bool isPhysicalReclamationEnabled() const noexcept { return mPhysicalReclamationEnabled; }
        const GCPressure& getPressure() const noexcept { return mPressure; }
        float getElapsedSeconds() const noexcept { return mElapsedSeconds; }
        size_t getRootCount() const noexcept { return mRoots.size(); }
        size_t getPendingSweepCount() const noexcept { return mPendingSweep.size(); }
        size_t getLastCollectedCount() const noexcept { return mLastCollectedCount; }
        double getLastCollectDurationMs() const noexcept { return mLastCollectDurationMs; }
        double getLastMarkDurationMs() const noexcept { return mLastMarkStats.totalMs; }
        double getLastSweepDurationMs() const noexcept { return mLastSweepDurationMs; }
        const GCMarkStats& getLastMarkStats() const noexcept { return mLastMarkStats; }
        void reportPressure(const GCPressure& pressure) noexcept { mPressure = pressure; }
        void recordObjectAllocation() noexcept { ++mPressure.allocations; }
        void recordChunkAllocation() noexcept { ++mPressure.chunks; }
        void recordRetirement() noexcept { ++mPressure.retired; }
        void registerPreRetirementCallback(Class* clazz, PreRetirementCallback callback);
        size_t addRetirementObserver(RetirementObserver observer);
        void removeRetirementObserver(size_t id);
        bool collectGarbage(bool immediateSweep = false, bool collectDefaultObjectRoots = true);
        void tickSweep();
        void tick(float deltaSeconds);

        void addRoot(Object* object);
        void removeRoot(Object* object);
        void addRootCollector(RootCollector collector);
        bool markReachable();
        // 返回的指针不增加引用计数，仅在对象未析构时有效。
        std::vector<Object*> collectUnreachablePreview();
        bool isMarked(const Object* object) const noexcept;

    private:
        std::unordered_map<Object*, size_t> mRoots;
        std::vector<RootCollector> mRootCollectors;
        std::atomic_size_t mGuardCount = 0;
        bool mSweeping = false;
        bool mCollecting = false;
        GCSettings mSettings;
        GCPressure mPressure;
        float mElapsedSeconds = 0.0f;
        const bool mPhysicalReclamationEnabled = true;
        const bool mAutomaticCollectionEnabled = true;
        bool mCollectDefaultObjectRoots = true;
        State mState = State::Idle;
        std::vector<Object*> mPendingSweep;
        std::vector<Object*> mMarkQueue;
        uint64_t mCurrentMarkEpoch = 0;
        std::unordered_map<Class*, PreRetirementCallback> mPreRetirementCallbacks;
        std::unordered_map<size_t, RetirementObserver> mRetirementObservers;
        size_t mNextObserverId = 1;
        size_t mLastCollectedCount = 0;
        double mLastCollectDurationMs = 0.0;
        double mLastSweepDurationMs = 0.0;
        GCMarkStats mLastMarkStats;
    };

    class GCScopeRoot
    {
    public:
        GCScopeRoot(GarbageCollector& collector, Object* object) : mCollector(collector), mObject(object) { mCollector.addRoot(mObject); }
        ~GCScopeRoot() { mCollector.removeRoot(mObject); }
        GCScopeRoot(const GCScopeRoot&) = delete;
        GCScopeRoot& operator=(const GCScopeRoot&) = delete;

    private:
        GarbageCollector& mCollector;
        Object* mObject;
    };

    class NoGCGuard
    {
    public:
        explicit NoGCGuard(GarbageCollector& collector) : mCollector(collector) { ++mCollector.mGuardCount; }
        ~NoGCGuard() { --mCollector.mGuardCount; }
        NoGCGuard(const NoGCGuard&) = delete;
        NoGCGuard& operator=(const NoGCGuard&) = delete;

    private:
        GarbageCollector& mCollector;
    };
}
