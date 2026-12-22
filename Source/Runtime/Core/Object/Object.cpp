#include "Object.h"
#include "GarbageCollector.h"

namespace hyp
{
    namespace
    {
        template <typename F>
        class TObjectReferenceVisitor final : public ObjectReferenceVisitor
        {
        public:
            explicit TObjectReferenceVisitor(F&& callable) noexcept
                : mCallable(std::forward<F>(callable)) {}

            void visit(Object* object) override
            {
                mCallable(object);
            }

        private:
            F mCallable;
        };

        template <typename F>
        TObjectReferenceVisitor(F&&) -> TObjectReferenceVisitor<F>;

        struct ConstructionContext
        {
            Object* owner = nullptr;
            ObjectFlags flags = ObjectFlags::None;
            ObjectHandle handle{};
            Guid guid{};
        };
        thread_local std::vector<ConstructionContext> gContextStack;
    }

    REGISTER_CLASS(Object)

    Object* createObject(Class* clazz, Object* owner, ObjectFlags flags)
    {
        assert(!enumHasAllFlags(flags, ObjectFlags::Default_Object));
        if (clazz->isAbstract())
        {
            return nullptr;
        }
        else
        {
            Guid guid = Guid::newGuid();
            ObjectHandle handle{};
            Object* object = clazz->allocate(handle);
            Object::pushConstructionContext(owner, flags, handle, guid);
            clazz->construct(object);
            Object::popConstructionContext();
            clazz->registerGuid(guid, object);
            return object;
        }
    }

    Object* createObject(HString className, Object* owner, ObjectFlags flags)
    {
        Class* clazz = Reflection::getClass(className);
        return createObject(clazz, owner, flags);
    }

    Object* restoreObject(Class* clazz, Object* owner, Guid guid, ObjectFlags flags)
    {
        assert(!clazz->isAbstract());
        ObjectHandle handle{};
        Object* object = clazz->allocate(handle);
        Object::pushConstructionContext(owner, flags, handle, guid);
        clazz->construct(object);
        Object::popConstructionContext();
        clazz->registerGuid(guid, object);
        return object;
    }

    void destroyObject(Object* object) noexcept
    {
        Class* clazz = object->getClass();
        ObjectHandle handle = object->getHandle();
        bool isDefaultObject = enumHasAllFlags(object->getFlags(), ObjectFlags::Default_Object);
        if (!isDefaultObject)
            clazz->unregisterGuid(object->getGuid(), object);
        object->invokePreDestroy();
        clazz->destruct(object);
        if (isDefaultObject)
        {
            std::free(object);
        }
        else
        {
            clazz->free(handle);
        }
    }

    void rebuildObject(Object* object) noexcept
    {
        NoGCGuard guard(GarbageCollector::get());
        Class* clazz = object->getClass();

        Object* owner = object->getOwner();
        ObjectFlags flags = object->getFlags();
        Guid guid = object->getGuid();
        ObjectHandle handle = object->getHandle();
        object->invokePreDestroy();
        enumRemoveFlags(flags, ObjectFlags::Pre_Destroyed);

        clazz->unregisterGuid(guid, object);
        clazz->destruct(object);

        Object::pushConstructionContext(owner, flags, handle, guid);
        clazz->construct(object);
        Object::popConstructionContext();

        clazz->registerGuid(guid, object);

    }

    void Object::pushConstructionContext(Object* owner, ObjectFlags flags, ObjectHandle handle, Guid guid)
    {
        gContextStack.emplace_back(ConstructionContext{ owner, flags, handle, guid });
    }

    void Object::popConstructionContext()
    {
        gContextStack.pop_back();
    }

    Object::Object() noexcept
    {
        assert(!gContextStack.empty());
        const auto& context = gContextStack.back();
        this->mGuid = context.guid;
        this->mOwner = context.owner;
        this->mFlags = context.flags;
        this->mHandle = context.handle;
    }

    Object::~Object() noexcept = default;

    void Object::invokePreDestroy()
    {
        if (enumHasAnyFlags(mFlags, ObjectFlags::Pre_Destroyed))
            return;
        NoGCGuard guard(GarbageCollector::get());
        enumAddFlags(mFlags, ObjectFlags::Pre_Destroyed);
        std::vector<std::pair<Object*, ObjectHandle>> owned;
        TObjectReferenceVisitor visitOwned([&](Object* child)
        {
            if (child && child->mOwner == this && !enumHasAnyFlags(child->mFlags, ObjectFlags::Default_Object))
                owned.emplace_back(child, child->getHandle());
        });
        visitObjectReferences(visitOwned);
        preDestroy();
        for (const auto& [child, handle] : owned)
        {
            if (handle.clazz && handle.clazz->isValid(handle) && child->mOwner == this
                && !enumHasAnyFlags(child->mFlags, ObjectFlags::Retired))
            {
                child->mOwner = nullptr;
            }
        }
    }

    void Object::preDestroy()
    {
    }

    void Object::visitObjectReferences(ObjectReferenceVisitor& visitor) const
    {
        for (const Property* property : getClass()->getReferenceProperties())
            property->visitObjectReferences(this, visitor);
    }

    void Object::retire()
    {
        Object* root = this;
        retireObjects(std::span<Object* const>(&root, 1));
    }

    void Object::retireObjects(std::span<Object* const> roots)
    {
        NoGCGuard guard(GarbageCollector::get());
        std::vector<Object*> pending(roots.begin(), roots.end());
        for (size_t index = 0; index < pending.size(); ++index)
        {
            Object* current = pending[index];
            if (!current)
                continue;
            if (enumHasAnyFlags(current->mFlags, ObjectFlags::Retired | ObjectFlags::Default_Object))
                continue;
            enumAddFlags(current->mFlags, ObjectFlags::Retired);
            current->getClass()->unregisterGuid(current->getGuid(), current);
            GarbageCollector::get().recordRetirement();
            TObjectReferenceVisitor visitOwned([&](Object* child)
            {
                if (child && child->mOwner == current)
                    pending.push_back(child);
            });
            current->visitObjectReferences(visitOwned);
        }
    }

    const Object* Object::getRoot() const noexcept
    {
        const Object* root = this;
        while (root->mOwner)
            root = root->mOwner;
        return root;
    }

    Object* Object::getRoot() noexcept
    {
        Object* root = this;
        while (root->mOwner)
            root = root->mOwner;
        return root;
    }

    void Object::preSave()
    {
    }

    void Object::postSave()
    {
    }

    void Object::postLoad()
    {
    }

    void Object::finalizeLoad()
    {
    }

    void Object::postCopy()
    {
    }

    void Object::finalizeCopy()
    {
    }

    template <> Type* Reflection::createType<Object>()
    {
        auto c = new TClass<Object>("Object");
        return c;
    }
}
