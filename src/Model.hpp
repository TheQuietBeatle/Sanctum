// Model.hpp
// The in-memory form of an imported 3D model (meshes on the GPU, materials, skeleton) and
// loadModel(), which builds it from a model file with Assimp (see Model.cpp).
// NavigationDemoGL.cpp loads every scene model, the player and Doom with loadModel() and draws
// each one with its own model matrix (Spec, Scenes: models loaded from external files, each placed
// by its own model matrix). Animator.hpp poses the skinned ones.
//
#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace sanctum {

// How a material handles transparency: Opaque (none), Mask (pixels below alphaCutoff are cut
// out, e.g. leaves), Blend (see-through, e.g. glass).
enum class AlphaMode { Opaque, Mask, Blend };

// Subset of a model material (glTF PBR, or OBJ/FBX Phong mapped to it) that the demo's
// model shader understands.
struct ModelMaterial {
    GLuint baseColorMap{};          // sRGB; 0 = none
    GLuint normalMap{};             // tangent space; 0 = none
    GLuint metallicRoughnessMap{};  // roughness in G, metallic in B; 0 = none
    glm::vec4 baseColorFactor{1.0F};
    float roughnessFactor{1.0F};
    AlphaMode alphaMode{AlphaMode::Opaque};
    float alphaCutoff{0.5F};
    bool doubleSided{false};
};

// One drawable piece. Node transforms are baked into the vertices at load time, so a
// whole model is drawn with a single model matrix.
// Vertex layout: position(3) normal(3) uv(2) tangent(4) = 12 floats.
// A model loaded with keepSkin has a second buffer per primitive: bone ids (ivec4, location 4)
// and weights (vec4, location 5); its positions stay in the mesh's bind space.
struct ModelPrimitive {
    GLuint vao{};
    GLuint vbo{};
    GLuint ebo{};
    GLuint boneVbo{};       // 0 unless skinned on the GPU
    GLsizei indexCount{};
    int material{-1};
    int node{-1};           // index into Model::nodes (-1 if unknown)
};

// Node of the scene tree (parents first). Used for GPU skinning and static subtree animation.
struct ModelNode {
    std::string name;
    int parent{-1};
    glm::mat4 local{1.0F}; // rest-pose transform relative to the parent
};

// A skinning bone: the node that moves it and its inverse bind (Assimp offset) matrix.
struct ModelBone {
    std::string name;
    int node{-1};
    glm::mat4 inverseBind{1.0F};
};

// A whole loaded model: what loadModel() returns.
struct Model {
    std::vector<ModelPrimitive> primitives;
    std::vector<ModelMaterial> materials;
    glm::vec3 boundsMin{0.0F}; // rest pose
    glm::vec3 boundsMax{0.0F};
    std::size_t triangleCount{0};
    std::vector<std::string> textures; // unique texture descriptions (filename + size)
    bool loaded{false};
    bool skinned{false};          // true: draw with the skinned shader and bone matrices
    std::vector<ModelNode> nodes; // scene node tree (parents first)
    std::vector<ModelBone> bones; // only when skinned; vertex bone ids index this

    // Width / height / depth of the rest-pose bounding box (used to scale models to real sizes).
    [[nodiscard]] glm::vec3 size() const { return boundsMax - boundsMin; }
    [[nodiscard]] int findNode(const std::string& name) const;
    [[nodiscard]] bool isNodeOrDescendant(int nodeIndex, int ancestorIndex) const;
    [[nodiscard]] glm::mat4 nodeWorldTransform(int nodeIndex) const;
};

// Loads a model with Assimp (.gltf/.glb, .obj and .fbx importers are built) and its external
// texture files (textures are shrunk to maxTextureSize).
// On failure prints a message and returns a Model with loaded == false.
// Skinned meshes are posed in their rest pose on the CPU and drawn like static ones, unless
// keepSkin is true: then bone ids/weights, the bones and the node tree are kept for GPU
// skinning (at most maxSkinBones bones, else the CPU rest pose is used).
constexpr int maxSkinBones = 200;
Model loadModel(const std::string& path, int maxTextureSize = 2048, bool keepSkin = false);

} // namespace sanctum
