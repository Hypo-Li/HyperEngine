#pragma once
#include "PythonBinding.h"

namespace hyp::py
{
    using SceneRef = Ref<Scene>;
    using EntityRef = Ref<Entity>;
    using ComponentRef = Ref<Component>;
    using TransformRef = Ref<Transform>;
    using MaterialRef = Ref<Material>;
    using MeshRef = Ref<Mesh>;
    using StaticMeshRef = Ref<StaticMesh, MeshRef>;
    using MeshRendererRef = Ref<MeshRenderer, ComponentRef>;
    using StaticMeshRendererRef = Ref<StaticMeshRenderer, MeshRendererRef>;
    using LightRef = Ref<Light, ComponentRef>;
    using DirectionalLightRef = Ref<DirectionalLight, LightRef>;
    using ColliderRef = Ref<Collider, ComponentRef>;
    using MeshColliderRef = Ref<MeshCollider, ColliderRef>;
}
