#pragma once
#include <atomic>
#include <concepts>
#include <cstddef>
#include <functional>
#include <utility>
#include <cstddef>
#include <functional>
#include <utility>

namespace hyp
{
    class RefCounted
    {
        template <typename T>
        friend class TRefCountPtr;
    public:
        RefCounted(const RefCounted&) = delete;
        RefCounted& operator=(const RefCounted&) = delete;
        RefCounted(RefCounted&&) = delete;
        RefCounted& operator=(RefCounted&&) = delete;

        size_t getRefCount() const noexcept
        {
            return mRefCount.load(std::memory_order_relaxed);
        }

    protected:
        RefCounted() noexcept : mRefCount(0) {}
        virtual ~RefCounted() noexcept = default;

    private:
        mutable std::atomic_size_t mRefCount;

        size_t incRef() const noexcept
        {
            return mRefCount.fetch_add(1, std::memory_order_relaxed) + 1;
        }

        size_t decRef() const noexcept
        {
            size_t old = mRefCount.fetch_sub(1, std::memory_order_release);
            if (old == 1)
            {
                std::atomic_thread_fence(std::memory_order_acquire);
                return 0;
            }
            return old - 1;
        }
    };

    template <typename T>
    class TRefCountPtr
    {
    public:
        TRefCountPtr() noexcept : mPtr(nullptr) {}

        TRefCountPtr(T* ptr) noexcept : mPtr(ptr) { if (ptr) mPtr->incRef(); }

        TRefCountPtr(const TRefCountPtr& other) noexcept : mPtr(other.mPtr) { if (mPtr) mPtr->incRef(); }

        TRefCountPtr(TRefCountPtr&& other) noexcept : mPtr(other.mPtr)
        {
            other.mPtr = nullptr;
        }

        template <typename U> requires std::convertible_to<U*, T*>
        TRefCountPtr(const TRefCountPtr<U>& other) noexcept : mPtr(other.get())
        {
            if (mPtr)
                mPtr->incRef();
        }

        ~TRefCountPtr() noexcept { reset(); }

        T* get() const noexcept
        {
            return mPtr;
        }

        void reset(T* ptr = nullptr) noexcept
        {
            if (mPtr == ptr)
                return;

            T* old = mPtr;
            mPtr = ptr;
            if (mPtr)
                mPtr->incRef();
            if (old && old->decRef() == 0)
                destroy(old);
        }

        TRefCountPtr& operator=(const TRefCountPtr& ref) noexcept
        {
            if (mPtr != ref.mPtr)
            {
                reset(ref.mPtr);
            }
            return *this;
        }

        TRefCountPtr& operator=(T* ptr) noexcept
        {
            if (mPtr != ptr)
            {
                reset(ptr);
            }
            return *this;
        }

        TRefCountPtr& operator=(TRefCountPtr&& ref) noexcept
        {
            if (this != &ref)
            {
                std::swap(mPtr, ref.mPtr);
            }
            return *this;
        }

        template <typename U> requires std::convertible_to<U*, T*>
        TRefCountPtr& operator=(const TRefCountPtr<U>& ref) noexcept
        {
            if (mPtr != ref.get())
            {
                reset(ref.get());
            }
            return *this;
        }

        operator T* () const noexcept
        {
            return mPtr;
        }

        T* operator->() noexcept
        {
            return mPtr;
        }

        T* operator->() const noexcept
        {
            return mPtr;
        }

        bool operator==(const TRefCountPtr& ref) const noexcept
        {
            return mPtr == ref.mPtr;
        }

        bool operator==(T* ptr) const noexcept
        {
            return mPtr == ptr;
        }

        operator bool() const noexcept
        {
            return mPtr != nullptr;
        }

        void swap(TRefCountPtr& other) noexcept
        {
            std::swap(mPtr, other.mPtr);
        }

        friend void swap(TRefCountPtr& a, TRefCountPtr& b) noexcept
        {
            a.swap(b);
        }

    private:
        static void destroy(T* ptr) noexcept
        {
            delete ptr;
        }

    private:
        T* mPtr;
    };
}

namespace std
{
    template <typename T>
    struct hash<hyp::TRefCountPtr<T>>
    {
        std::size_t operator()(const hyp::TRefCountPtr<T>& ref) const noexcept
        {
            return std::hash<T*>()(ref.get());
        }
    };
}
