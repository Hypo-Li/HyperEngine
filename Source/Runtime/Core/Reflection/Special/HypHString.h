#pragma once
#include <Core/Common/Api.h>
#include "../Special.h"

namespace hyp
{
    class HYP_TYPE_API HypHString : public Special
    {
        friend struct TSpecialReflector<HString>;
    public:
        virtual void construct(void* instance) const override
        {
            std::construct_at(static_cast<HString*>(instance));
        }

        virtual void destruct(void* instance) const override
        {
            std::destroy_at(static_cast<HString*>(instance));
        }

        virtual bool compare(const void* lhs, const void* rhs) const override
        {
            return *static_cast<const HString*>(lhs) == *static_cast<const HString*>(rhs);
        }

        std::string_view toStringView(const void* instance) const
        {
            return static_cast<const HString*>(instance)->toStringView();
        }

        const char* toCString(const void* instance) const
        {
            return static_cast<const HString*>(instance)->toCString();
        }

    private:
        HypHString() : Special("HString", sizeof(HString), Case::HypHString) {}
    };

    template <>
    struct TSpecialReflector<HString>
    {
        static Type* create() { return new HypHString; }
    };
}
