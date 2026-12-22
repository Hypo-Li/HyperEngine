#pragma once

#include "Spec.h"
#include <Engine/Mesh/StaticMesh.h>

namespace hyp::tool
{
    StaticMesh* importMesh(const MeshSpec& spec, std::string& error);
}
