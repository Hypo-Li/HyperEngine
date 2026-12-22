#include "Reflection.h"
#include <unordered_map>

namespace hyp
{
    void Structure::buildReferenceCaches() const
    {
        if (mReferenceCacheBuilt)
            return;

        struct PropDep
        {
            Property* property = nullptr;
            bool directHit = false;
            std::vector<const Structure*> structDeps;
        };

        struct NodeInfo
        {
            const Structure* structure = nullptr;
            bool hasRefs = false;
            std::vector<PropDep> propDeps;
            std::vector<size_t> reverseDeps;
        };

        std::vector<NodeInfo> nodes;
        std::unordered_map<const Structure*, size_t> indexByStructure;

        auto getOrAddNode = [&](const Structure* structure) -> size_t
        {
            auto [it, inserted] = indexByStructure.emplace(structure, nodes.size());
            if (inserted)
                nodes.push_back(NodeInfo{ .structure = structure });
            return it->second;
        };

        auto collectTypeDeps = [&](auto& self, const Type* type, bool& outDirectHit, std::vector<const Structure*>& outStructDeps) -> void
        {
            if (!type)
                return;

            switch (type->getKind())
            {
            case Type::Kind::Class:
                outDirectHit = true;
                return;
            case Type::Kind::Structure:
            {
                const auto* structure = static_cast<const Structure*>(type);
                if (structure->mReferenceCacheBuilt)
                {
                    if (!structure->mReferenceProperties.empty())
                        outDirectHit = true;
                    return;
                }
                outStructDeps.push_back(structure);
                return;
            }
            case Type::Kind::Special:
            {
                const auto* special = static_cast<const Special*>(type);
                switch (special->getCase())
                {
                case Special::Case::StdArray:
                    self(self, static_cast<const StdArray*>(special)->getElementType(), outDirectHit, outStructDeps);
                    return;
                case Special::Case::StdList:
                    self(self, static_cast<const StdList*>(special)->getElementType(), outDirectHit, outStructDeps);
                    return;
                case Special::Case::StdSet:
                    self(self, static_cast<const StdSet*>(special)->getElementType(), outDirectHit, outStructDeps);
                    return;
                case Special::Case::StdUnorderedSet:
                    self(self, static_cast<const StdUnorderedSet*>(special)->getElementType(), outDirectHit, outStructDeps);
                    return;
                case Special::Case::StdVector:
                    self(self, static_cast<const StdVector*>(special)->getElementType(), outDirectHit, outStructDeps);
                    return;
                case Special::Case::StdOptional:
                    self(self, static_cast<const StdOptional*>(special)->getValueType(), outDirectHit, outStructDeps);
                    return;
                case Special::Case::StdPair:
                {
                    const auto* pairType = static_cast<const StdPair*>(special);
                    self(self, pairType->getFirstType(), outDirectHit, outStructDeps);
                    self(self, pairType->getSecondType(), outDirectHit, outStructDeps);
                    return;
                }
                case Special::Case::StdMap:
                {
                    const auto* mapType = static_cast<const StdMap*>(special);
                    self(self, mapType->getKeyType(), outDirectHit, outStructDeps);
                    self(self, mapType->getValueType(), outDirectHit, outStructDeps);
                    return;
                }
                case Special::Case::StdUnorderedMap:
                {
                    const auto* mapType = static_cast<const StdUnorderedMap*>(special);
                    self(self, mapType->getKeyType(), outDirectHit, outStructDeps);
                    self(self, mapType->getValueType(), outDirectHit, outStructDeps);
                    return;
                }
                case Special::Case::StdVariant:
                    for (Type* altType : static_cast<const StdVariant*>(special)->getTypes())
                        self(self, altType, outDirectHit, outStructDeps);
                    return;
                case Special::Case::StdString:
                case Special::Case::HypHString:
                case Special::Case::HypBulkData:
                case Special::Case::HypObjSoftRef:
                    return;
                }
                return;
            }
            case Type::Kind::Fundamental:
            case Type::Kind::Enumeration:
                return;
            }
        };

        getOrAddNode(this);

        // 1. 仅展开本次涉及的未构建 Structure，避免在容器内触发环状递归。
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const Structure* current = nodes[i].structure;
            for (Property* property : current->mProperties)
            {
                if (enumHasAnyFlags(property->getFlags(), PropertyFlags::Non_Owning))
                    continue;

                PropDep propDep;
                propDep.property = property;
                collectTypeDeps(collectTypeDeps, property->getDeclaredType(), propDep.directHit, propDep.structDeps);
                if (propDep.directHit)
                    nodes[i].hasRefs = true;

                for (const Structure* dep : propDep.structDeps)
                {
                    const size_t depIndex = getOrAddNode(dep);
                    nodes[depIndex].reverseDeps.push_back(i);
                }

                if (propDep.directHit || !propDep.structDeps.empty())
                    nodes[i].propDeps.push_back(std::move(propDep));
            }
        }

        // 2. 从直接命中的节点沿反向依赖传播可达性。
        std::vector<size_t> worklist;
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            if (nodes[i].hasRefs)
                worklist.push_back(i);
        }
        while (!worklist.empty())
        {
            const size_t currentIndex = worklist.back();
            worklist.pop_back();
            for (size_t parentIndex : nodes[currentIndex].reverseDeps)
            {
                if (!nodes[parentIndex].hasRefs)
                {
                    nodes[parentIndex].hasRefs = true;
                    worklist.push_back(parentIndex);
                }
            }
        }

        // 3. 按声明顺序生成完整引用属性列表，全部准备好后再发布完成状态。
        for (const NodeInfo& node : nodes)
        {
            node.structure->mReferenceProperties.clear();
            for (const PropDep& propDep : node.propDeps)
            {
                bool keep = propDep.directHit;
                if (!keep)
                {
                    for (const Structure* dep : propDep.structDeps)
                    {
                        if (nodes[indexByStructure[dep]].hasRefs)
                        {
                            keep = true;
                            break;
                        }
                    }
                }
                if (keep)
                    node.structure->mReferenceProperties.push_back(propDep.property);
            }
        }
        for (const NodeInfo& node : nodes)
            node.structure->mReferenceCacheBuilt = true;
    }

    bool Structure::hasObjectReferences() const
    {
        return !getReferenceProperties().empty();
    }

    std::span<Property* const> Structure::getReferenceProperties() const
    {
        if (!mReferenceCacheBuilt)
            buildReferenceCaches();
        return mReferenceProperties;
    }

    void visitStructureObjectReferences(const Structure* structure, const void* instance, ObjectReferenceVisitor& visitor)
    {
        for (const Property* property : structure->getReferenceProperties())
            property->visitObjectReferences(instance, visitor);
    }
}
