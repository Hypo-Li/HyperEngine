#pragma once
#include <Core/Common/Api.h>

#include "ScriptMetadata.h"

#include <Core/Common/HString.h>
#include <Core/Object/Object.h>

#include <string>
#include <utility>
#include <vector>

namespace hyp
{
    class HYP_API Script : public Object
    {
        REFLECT_CLASS(Script)
    public:
        const std::string& getSource() const noexcept
        {
            return mSource;
        }

        void setSource(std::string source)
        {
            mSource = std::move(source);
        }

        HString getAssemblyName() const noexcept
        {
            return mAssemblyName;
        }

        void setAssemblyName(HString assemblyName) noexcept
        {
            mAssemblyName = assemblyName;
        }

        const std::vector<HString>& getReferences() const noexcept
        {
            return mReferences;
        }

        void setReferences(std::vector<HString> references)
        {
            mReferences = std::move(references);
        }

        const std::vector<ScriptTypeInfo>& getTypes() const noexcept
        {
            return mTypes;
        }

        void setTypes(std::vector<ScriptTypeInfo> types)
        {
            mTypes = std::move(types);
        }

        // 恰好只有一个这种类型的非抽象脚本类时返回它的全名, 否则返回空
        HString findDefaultTypeName(ScriptTypeKind kind) const noexcept;

        // 按基类到派生类的顺序, 只含本文件里能解析到的类型的字段
        std::vector<const ScriptFieldInfo*> collectFields(HString typeName) const;

    private:
        std::string mSource;
        HString mAssemblyName = "Game"_hs;
        std::vector<HString> mReferences;
        // 最近一次编译成功得到的、只含本文件声明的类型
        std::vector<ScriptTypeInfo> mTypes;
    };

    template <> HYP_API Type* Reflection::createType<Script>();
}
