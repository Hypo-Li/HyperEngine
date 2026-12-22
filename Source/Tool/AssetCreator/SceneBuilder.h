#pragma once
#include "Spec.h"

#include <Engine/Font/Font.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Mesh/StaticMesh.h>
#include <Engine/Physics/CompoundCollision.h>
#include <Engine/Physics/ConvexHull.h>

#include <string>
#include <unordered_map>

namespace hyp::tool
{
    bool isStaticMeshAsset(const std::string& assetPath);
    bool isFontAsset(const std::string& assetPath);
    bool isConvexHullAsset(const std::string& assetPath);
    bool isCompoundCollisionAsset(const std::string& assetPath);
    bool isSceneAsset(const std::string& assetPath);

    StaticMesh* loadStaticMesh(const std::string& assetPath);
    Font* loadFont(const std::string& assetPath);
    ConvexHull* loadConvexHull(const std::string& assetPath);
    CompoundCollision* loadCompoundCollision(const std::string& assetPath);

    Font* buildFont(const FontSpec& spec, std::string& outError);
    ConvexHull* buildConvexHull(const ConvexHullSpec& spec);
    CompoundCollision* buildCompoundCollision(
        const CompoundCollisionSpec& spec,
        const std::unordered_map<std::string, ConvexHull*>& preparedConvexHulls,
        std::string& outError);

    Scene* buildScene(
        const SceneSpec& spec,
        const std::unordered_map<std::string, StaticMesh*>& preparedMeshes,
        const std::unordered_map<std::string, Font*>& preparedFonts,
        const std::unordered_map<std::string, ConvexHull*>& preparedConvexHulls,
        const std::unordered_map<std::string, CompoundCollision*>& preparedCompoundCollisions,
        std::string& outError);
}
