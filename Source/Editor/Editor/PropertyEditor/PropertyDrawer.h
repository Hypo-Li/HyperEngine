#pragma once
#include <Core/Common/HString.h>
#include <Core/Object/Object.h>
#include <Core/Reflection/Reflection.h>

#include <functional>
#include <unordered_map>

namespace hyp
{
    class HypObjSoftRef;
}

namespace hyp::ed
{
    class AssetBrowser;
    class ThumbnailProvider;

    struct DrawContext
    {
        Object& object;
        const Property& property;
        AssetBrowser& assetBrowser;
        ThumbnailProvider& thumbnailProvider;

        // 下拉框/资产选择这类离散选择设为 true, 改动当场记 undo, 不走手势跟踪。
        bool discrete = false;

        // 选中的对象由外层写回属性。
        bool objectPicked = false;
        Object* pickedObject = nullptr;
    };

    using PropertyDrawFn = std::function<bool(DrawContext& context, void* value)>;

    // 内置分支用它画所有目标是 Component 的 TObjSoftRef 属性, 需要禁止留空的自定义绘制器传 allowNone = false 复用。
    bool drawComponentSoftRef(DrawContext& context, const HypObjSoftRef& softRef, void* value, bool allowNone);

    struct RowSpec
    {
        const char* label;
        float rowMultiplier = 1.0f;
        bool discrete = false;
        bool resettable = false;
    };

    class IGroupRowHost
    {
    public:
        virtual ~IGroupRowHost() = default;

        virtual const void* current() = 0;

        virtual void* edit() = 0;

        virtual void row(const RowSpec& spec, const std::function<bool()>& widget, const std::function<void()>& onReset) = 0;
    };

    struct GroupDrawContext
    {
        Object& object;
        const Property& property;
        AssetBrowser& assetBrowser;
        ThumbnailProvider& thumbnailProvider;
        IGroupRowHost& host;

        template <typename T>
        const T& current() const
        {
            return *static_cast<const T*>(host.current());
        }

        template <typename T>
        T& edit()
        {
            return *static_cast<T*>(host.edit());
        }

        void row(const RowSpec& spec, const std::function<bool()>& widget, const std::function<void()>& onReset = {})
        {
            host.row(spec, widget, onReset);
        }
    };

    using GroupDrawFn = std::function<void(GroupDrawContext& context)>;

    // 查找顺序: 按属性 -> 按类型 -> 内置。
    class PropertyDrawerRegistry
    {
    public:
        static PropertyDrawerRegistry& get();

        void registerPropertyDrawer(Class* declaringClass, HString propertyName, PropertyDrawFn drawer);

        void registerTypeDrawer(Type* type, PropertyDrawFn drawer);

        const PropertyDrawFn* findPropertyDrawer(const Class* declaringClass, HString propertyName) const;

        const PropertyDrawFn* findTypeDrawer(const Type* type) const;

        void registerGroupDrawer(Class* declaringClass, HString propertyName, GroupDrawFn drawer);

        const GroupDrawFn* findGroupDrawer(const Class* declaringClass, HString propertyName) const;

    private:
        std::unordered_map<const Class*, std::unordered_map<HString, PropertyDrawFn>> mPropertyDrawers;
        std::unordered_map<const Type*, PropertyDrawFn> mTypeDrawers;
        std::unordered_map<const Class*, std::unordered_map<HString, GroupDrawFn>> mGroupDrawers;
    };

    template <typename Owner, typename Declared>
    struct PropertyDrawerRegistrar
    {
        PropertyDrawerRegistrar(HString propertyName, std::function<bool(DrawContext&, Declared&)> drawer)
        {
            PropertyDrawerRegistry::get().registerPropertyDrawer(Owner::staticClass(), propertyName,
                [drawer = std::move(drawer)](DrawContext& context, void* value)
                {
                    return drawer(context, *static_cast<Declared*>(value));
                });
        }
    };

    template <typename Owner>
    struct PropertyGroupDrawerRegistrar
    {
        PropertyGroupDrawerRegistrar(HString propertyName, GroupDrawFn drawer)
        {
            PropertyDrawerRegistry::get().registerGroupDrawer(Owner::staticClass(), propertyName, std::move(drawer));
        }
    };

    template <typename Declared>
    struct TypeDrawerRegistrar
    {
        explicit TypeDrawerRegistrar(std::function<bool(DrawContext&, Declared&)> drawer)
        {
            PropertyDrawerRegistry::get().registerTypeDrawer(Reflection::getType<Declared>(),
                [drawer = std::move(drawer)](DrawContext& context, void* value)
                {
                    return drawer(context, *static_cast<Declared*>(value));
                });
        }
    };
}
