// Model.cpp
// Implements loadModel() (see Model.hpp): reads a 3D model file with the Assimp library,
// loads its textures, and uploads its meshes to the GPU as vertex/index buffers.
//
// NavigationDemoGL.cpp calls loadModel() once per model file at start-up (books, shelves, Doom,
// Doctor Strange, the relics, ...). Each loaded Model is later drawn with its own model matrix.
// The player (Doctor Strange) and Doom are loaded with keepSkin = true, so Animator.cpp can
// bend their skeletons on the GPU; every other model is static.
//
// Spec, Scenes: the world is built from imported 3D models, loaded at run time from external
// files (.obj, .fbx, .gltf here), and every model is textured.
#include "Model.hpp"

#include "Texture.hpp"

#include <assimp/GltfMaterial.h>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sanctum {
namespace {

// position(3) + normal(3) + uv(2) + tangent(4), the vertex layout described in Model.hpp
constexpr int floatsPerVertex = 12;

// Converts an Assimp 4x4 matrix into a glm matrix (the maths library the rest of the project uses).
glm::mat4 toGlm(const aiMatrix4x4& m) {
    // Assimp matrices are row-major; glm is column-major.
    return glm::transpose(glm::mat4(m.a1, m.a2, m.a3, m.a4, m.b1, m.b2, m.b3, m.b4,
                                    m.c1, m.c2, m.c3, m.c4, m.d1, m.d2, m.d3, m.d4));
}

// Per-file helper: finds and loads a model's texture images (each image loaded once, thanks to
// `cache`) and converts Assimp materials into ModelMaterial. Used only by loadModel().
struct Loader {
    const aiScene* scene{};
    std::filesystem::path baseDir;
    int maxTextureSize{};
    std::map<std::string, GLuint> cache; // the same image can back several material slots
    std::vector<std::string> loadedTextures;
    std::map<std::string, bool> seenTextures;

    // Resolves a material's texture path relative to the model. Exporters often store an
    // absolute path from the artist's machine, so the bare file name is tried as well.
    std::string resolve(const std::string& raw) const {
        std::string uri = raw;
        std::replace(uri.begin(), uri.end(), '\\', '/');
        const std::filesystem::path relative = std::filesystem::u8path(uri);
        for (const std::filesystem::path& candidate :
             {baseDir / relative, baseDir / relative.filename(), baseDir / "textures" / relative.filename()}) {
            std::error_code error;
            if (std::filesystem::exists(candidate, error)) {
                return candidate.string();
            }
        }
        return (baseDir / relative).string();
    }

    // Loads the first texture of `type` (diffuse, normal, ...) used by `material`.
    // srgb: true for colour images. Returns the OpenGL texture id, or 0 if there is none.
    GLuint texture(const aiMaterial& material, aiTextureType type, bool srgb) {
        if (material.GetTextureCount(type) == 0) {
            return 0;
        }
        aiString path;
        if (material.GetTexture(type, 0, &path) != AI_SUCCESS || path.length == 0) {
            return 0;
        }
        if (path.data[0] == '*' || scene->GetEmbeddedTexture(path.C_Str()) != nullptr) {
            std::printf("  embedded texture %s skipped (only external image files are supported)\n", path.C_Str());
            return 0;
        }
        const std::string file = resolve(path.C_Str());
        const std::string key = file + (srgb ? "|srgb" : "|linear");
        if (const auto it = cache.find(key); it != cache.end()) {
            return it->second;
        }
        // Assimp gives OpenGL-style UVs (v = 0 at the bottom), so images are flipped on load.
        int width = 0;
        int height = 0;
        const GLuint textureId = loadTexture(file.c_str(), srgb, true, maxTextureSize, &width, &height);
        cache[key] = textureId;
        const std::string fileName = std::filesystem::u8path(file).filename().string();
        if (textureId != 0 && seenTextures.emplace(fileName, true).second) {
            char description[256]{};
            std::snprintf(description, sizeof(description), "%s (%dx%d)", fileName.c_str(), width, height);
            loadedTextures.emplace_back(description);
        }
        return textureId;
    }

    // Tries several texture types in order and returns the first one that exists (0 if none).
    GLuint firstTexture(const aiMaterial& material, std::initializer_list<aiTextureType> types, bool srgb) {
        for (aiTextureType type : types) {
            if (const GLuint textureId = texture(material, type, srgb)) {
                return textureId;
            }
        }
        return 0;
    }

    // Converts one Assimp material into the ModelMaterial the model shader uses: the colour, normal
    // and roughness maps, the base colour, the roughness, and the transparency mode.
    // isObj: the file is an .obj (they store normal maps differently). Called once per material.
    ModelMaterial material(const aiMaterial& source, bool isObj) {
        ModelMaterial result;
        result.baseColorMap = firstTexture(source, {aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE}, true);
        // glTF metallic-roughness map (roughness in G).
        result.metallicRoughnessMap = firstTexture(source, {aiTextureType_DIFFUSE_ROUGHNESS, aiTextureType_UNKNOWN}, false);
        // OBJ files usually put their normal map in "map_bump", which Assimp reports as HEIGHT.
        result.normalMap = isObj ? firstTexture(source, {aiTextureType_NORMALS, aiTextureType_HEIGHT}, false)
                              : texture(source, aiTextureType_NORMALS, false);

        aiColor4D color(1.0F, 1.0F, 1.0F, 1.0F);
        float glossiness = 0.0F;
        float roughness = 0.0F;
        float shininess = 0.0F;
        if (source.Get(AI_MATKEY_GLOSSINESS_FACTOR, glossiness) == AI_SUCCESS) {
            // Older Sketchfab exports (the magic ring) use KHR_materials_pbrSpecularGlossiness.
            source.Get(AI_MATKEY_COLOR_DIFFUSE, color);
            result.roughnessFactor = 1.0F - glossiness;
        } else {
            if (source.Get(AI_MATKEY_BASE_COLOR, color) != AI_SUCCESS) {
                source.Get(AI_MATKEY_COLOR_DIFFUSE, color);
            }
            if (source.Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS) {
                result.roughnessFactor = roughness;
            } else if (source.Get(AI_MATKEY_SHININESS, shininess) == AI_SUCCESS && shininess > 0.0F) {
                result.roughnessFactor = std::sqrt(2.0F / (shininess + 2.0F)); // Phong exponent -> roughness
            } else {
                result.roughnessFactor = 0.8F;
            }
        }
        result.baseColorFactor = {color.r, color.g, color.b, color.a};

        aiString alphaMode;
        float opacity = 1.0F;
        if (source.Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) == AI_SUCCESS) {
            const std::string mode = alphaMode.C_Str();
            result.alphaMode = mode == "BLEND" ? AlphaMode::Blend : mode == "MASK" ? AlphaMode::Mask : AlphaMode::Opaque;
            source.Get(AI_MATKEY_GLTF_ALPHACUTOFF, result.alphaCutoff);
        } else if (source.Get(AI_MATKEY_OPACITY, opacity) == AI_SUCCESS && opacity < 0.999F) {
            result.alphaMode = AlphaMode::Blend;
            result.baseColorFactor.a *= opacity;
        }
        // Two-sided materials (e.g. thin leaves or cloth) are drawn without back-face culling.
        int twoSided = 0;
        result.doubleSided = source.Get(AI_MATKEY_TWOSIDED, twoSided) == AI_SUCCESS && twoSided != 0;
        return result;
    }
};

// World transform of a node in the scene's rest pose (its parents' transforms included).
glm::mat4 nodeWorld(const aiNode* node) {
    glm::mat4 transform(1.0F);
    for (; node != nullptr; node = node->mParent) {
        transform = toGlm(node->mTransformation) * transform;
    }
    return transform;
}

// Per-vertex rest-pose transforms of a skinned mesh: for each vertex, the weighted sum of
// (bone node's rest world transform * bone offset (inverse bind) matrix). This is what a GPU
// skinning shader computes with the rest pose, done once at load time. glTF ignores a
// skinned mesh's own node transform, so its vertices only make sense this way. Vertices
// without weights keep `world`.
// Called by uploadMesh() for every mesh that has bones.
std::vector<glm::mat4> restPoseSkin(const aiScene& scene, const aiMesh& mesh, const glm::mat4& world) {
    std::vector<glm::mat4> skin(mesh.mNumVertices, glm::mat4(0.0F));
    std::vector<float> weightSum(mesh.mNumVertices, 0.0F);
    for (unsigned boneSlot = 0; boneSlot < mesh.mNumBones; ++boneSlot) {
        const aiBone& bone = *mesh.mBones[boneSlot];
        const aiNode* node = scene.mRootNode->FindNode(bone.mName);
        if (node == nullptr) continue;
        // Each bone lists the vertices it moves and how strongly (the weight).
        const glm::mat4 boneMatrix = nodeWorld(node) * toGlm(bone.mOffsetMatrix);
        for (unsigned weightSlot = 0; weightSlot < bone.mNumWeights; ++weightSlot) {
            const aiVertexWeight& vertexWeight = bone.mWeights[weightSlot];
            if (vertexWeight.mVertexId >= mesh.mNumVertices || vertexWeight.mWeight <= 0.0F) continue;
            skin[vertexWeight.mVertexId] += boneMatrix * vertexWeight.mWeight;
            weightSum[vertexWeight.mVertexId] += vertexWeight.mWeight;
        }
    }
    for (unsigned vertex = 0; vertex < mesh.mNumVertices; ++vertex) {
        // Divide by the total weight so the weights add up to 1.
        skin[vertex] = weightSum[vertex] > 0.0F ? skin[vertex] * (1.0F / weightSum[vertex]) : world;
    }
    return skin;
}

// Collects the bones of a GPU-skinned model across its meshes (one list, keyed by name).
struct SkinBuild {
    Model& model;
    std::map<std::string, int> nodeIndex;
    std::map<std::string, int> boneIndex;

    // Returns the model-wide index of a bone, adding it to model.bones the first time it is seen.
    int bone(const aiBone& assimpBone) {
        const std::string name = assimpBone.mName.C_Str();
        const auto found = boneIndex.find(name);
        if (found != boneIndex.end()) return found->second;
        const auto node = nodeIndex.find(name);
        model.bones.push_back({name, node == nodeIndex.end() ? -1 : node->second, toGlm(assimpBone.mOffsetMatrix)});
        const int index = static_cast<int>(model.bones.size()) - 1;
        boneIndex.emplace(name, index);
        return index;
    }
};

// Stores the scene tree parents first, for the animator and static subtree transforms.
// Recursive: adds `node`, then all its children. nodePtrIndex / nodeNameIndex map each Assimp node
// (by pointer / by name) to its index in model.nodes. Called once by loadModel().
void collectNodes(const aiNode& node, int parent, Model& model, std::map<const aiNode*, int>& nodePtrIndex,
                  std::map<std::string, int>* nodeNameIndex) {
    const int index = static_cast<int>(model.nodes.size());
    model.nodes.push_back({node.mName.C_Str(), parent, toGlm(node.mTransformation)});
    nodePtrIndex.emplace(&node, index);
    if (nodeNameIndex) nodeNameIndex->emplace(node.mName.C_Str(), index);
    for (unsigned child = 0; child < node.mNumChildren; ++child) {
        collectNodes(*node.mChildren[child], index, model, nodePtrIndex, nodeNameIndex);
    }
}

// Per-vertex bone influences (up to 4, largest first, weights summing to 1).
struct Influences {
    int id[4]{0, 0, 0, 0};
    float weight[4]{0.0F, 0.0F, 0.0F, 0.0F};

    // Inserts one influence, keeping the 4 strongest in descending order (weaker ones are dropped).
    void add(int bone, float boneWeight) {
        for (int slot = 0; slot < 4; ++slot) {
            if (boneWeight > weight[slot]) {
                for (int shifted = 3; shifted > slot; --shifted) { id[shifted] = id[shifted - 1]; weight[shifted] = weight[shifted - 1]; }
                id[slot] = bone; weight[slot] = boneWeight;
                return;
            }
        }
    }
};

// Converts one Assimp mesh into a ModelPrimitive (VAO + vertex buffer + index buffer on the GPU)
// and adds it to model.primitives. world: the node's transform, baked into the vertices.
// boundsMin / boundsMax: grown to include this mesh. gpuSkin: non-null when the model keeps its
// skeleton for GPU skinning. Called by uploadNode() for every mesh of every node.
void uploadMesh(const aiScene& scene, const aiMesh& mesh, const glm::mat4& world, int nodeIndex, Model& model,
                glm::vec3& boundsMin, glm::vec3& boundsMax, SkinBuild* gpuSkin) {
    const bool skinned = mesh.HasBones();
    const bool onGpu = skinned && gpuSkin != nullptr;
    // The rest pose gives the bounds (and, when not skinned on the GPU, the vertices).
    const std::vector<glm::mat4> skin = skinned ? restPoseSkin(scene, mesh, world) : std::vector<glm::mat4>{};
    const glm::mat4& firstTransform = skinned && !skin.empty() ? skin[0] : world;
    // A negative determinant means the transform mirrors the mesh (e.g. scale -1 on one axis).
    // NOTE: for a skinned mesh only the first vertex's transform is checked; if other vertices had
    // a mirrored transform and the first did not (or the reverse), their triangles would face the
    // wrong way.
    const bool mirrored = glm::determinant(glm::mat3(firstTransform)) < 0.0F;

    std::vector<Influences> influences;
    std::vector<glm::mat4> unweighted; // GPU skin: bind-space transform for vertices without weights
    if (onGpu) {
        influences.resize(mesh.mNumVertices);
        int firstBone = -1;
        glm::mat4 firstBoneRest(1.0F);
        for (unsigned boneSlot = 0; boneSlot < mesh.mNumBones; ++boneSlot) {
            const aiBone& bone = *mesh.mBones[boneSlot];
            const int boneId = gpuSkin->bone(bone);
            if (firstBone < 0) {
                firstBone = boneId;
                const aiNode* node = scene.mRootNode->FindNode(bone.mName);
                firstBoneRest = (node ? nodeWorld(node) : glm::mat4(1.0F)) * toGlm(bone.mOffsetMatrix);
            }
            for (unsigned weightSlot = 0; weightSlot < bone.mNumWeights; ++weightSlot) {
                const aiVertexWeight& vertexWeight = bone.mWeights[weightSlot];
                if (vertexWeight.mVertexId < mesh.mNumVertices && vertexWeight.mWeight > 0.0F) influences[vertexWeight.mVertexId].add(boneId, vertexWeight.mWeight);
            }
        }
        // A vertex without weights follows the mesh's first bone, pre-transformed so that it
        // lands where `world` puts it vertexInfluences the rest pose.
        const glm::mat4 toBind = glm::inverse(firstBoneRest) * world;
        unweighted.assign(mesh.mNumVertices, glm::mat4(1.0F));
        for (unsigned vertex = 0; vertex < mesh.mNumVertices; ++vertex) {
            Influences& vertexInfluences = influences[vertex];
            const float sum = vertexInfluences.weight[0] + vertexInfluences.weight[1] + vertexInfluences.weight[2] + vertexInfluences.weight[3];
            if (sum > 0.0F) {
                for (float& weight : vertexInfluences.weight) weight /= sum;
            } else {
                vertexInfluences = Influences{};
                vertexInfluences.id[0] = std::max(firstBone, 0);
                vertexInfluences.weight[0] = 1.0F;
                unweighted[vertex] = toBind;
            }
        }
    }

    std::vector<float> vertices(static_cast<std::size_t>(mesh.mNumVertices) * floatsPerVertex, 0.0F);
    for (unsigned vertex = 0; vertex < mesh.mNumVertices; ++vertex) {
        float* vertexData = &vertices[static_cast<std::size_t>(vertex) * floatsPerVertex];
        const glm::mat4& rest = skinned ? skin[vertex] : world;
        const aiVector3D& sourcePosition = mesh.mVertices[vertex];
        const glm::vec3 restPos = glm::vec3(rest * glm::vec4(sourcePosition.x, sourcePosition.y, sourcePosition.z, 1.0F));
        boundsMin = glm::min(boundsMin, restPos);
        boundsMax = glm::max(boundsMax, restPos);
        // GPU skin: keep bind-space data (the shader applies the bones).
        const glm::mat4& transform = onGpu ? unweighted[vertex] : rest;
        const glm::mat3 linear(transform);
        // Normals use the inverse-transpose of the transform, so they stay perpendicular to the surface
        // even when the transform scales unevenly.
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));
        const glm::vec3 pos = glm::vec3(transform * glm::vec4(sourcePosition.x, sourcePosition.y, sourcePosition.z, 1.0F));
        vertexData[0] = pos.x; vertexData[1] = pos.y; vertexData[2] = pos.z;

        glm::vec3 normal(0.0F, 1.0F, 0.0F);
        if (mesh.HasNormals()) {
            const aiVector3D& sourceNormal = mesh.mNormals[vertex];
            normal = glm::normalize(normalMatrix * glm::vec3(sourceNormal.x, sourceNormal.y, sourceNormal.z));
        }
        vertexData[3] = normal.x; vertexData[4] = normal.y; vertexData[5] = normal.z;

        if (mesh.HasTextureCoords(0)) {
            // UV texture coordinates (first UV set only)
            vertexData[6] = mesh.mTextureCoords[0][vertex].x;
            vertexData[7] = mesh.mTextureCoords[0][vertex].y;
        }

        // A zero tangent tells the shader to skip normal mapping for this vertex.
        if (mesh.HasTangentsAndBitangents()) {
            const aiVector3D& sourceTangent = mesh.mTangents[vertex];
            const aiVector3D& sourceBitangent = mesh.mBitangents[vertex];
            const glm::vec3 tangent = linear * glm::vec3(sourceTangent.x, sourceTangent.y, sourceTangent.z);
            const glm::vec3 bitangent = linear * glm::vec3(sourceBitangent.x, sourceBitangent.y, sourceBitangent.z);
            if (glm::dot(tangent, tangent) > 1e-12F) {
                const glm::vec3 unit = glm::normalize(tangent);
                vertexData[8] = unit.x; vertexData[9] = unit.y; vertexData[10] = unit.z;
                // The shader rebuilds the bitangent as cross(N, T) * w.
                vertexData[11] = glm::dot(glm::cross(normal, unit), bitangent) < 0.0F ? -1.0F : 1.0F;
            }
        }
    }

    std::vector<unsigned> indices;
    indices.reserve(static_cast<std::size_t>(mesh.mNumFaces) * 3);
    for (unsigned faceIndex = 0; faceIndex < mesh.mNumFaces; ++faceIndex) {
        const aiFace& face = mesh.mFaces[faceIndex];
        if (face.mNumIndices != 3) {
            continue; // points and lines are not drawn
        }
        // A mirroring transform flips triangle winding; swap to keep front faces CCW.
        indices.insert(indices.end(), {face.mIndices[0], face.mIndices[mirrored ? 2 : 1],
                                       face.mIndices[mirrored ? 1 : 2]});
    }
    if (indices.empty()) {
        return;
    }

    ModelPrimitive primitive;
    primitive.indexCount = static_cast<GLsizei>(indices.size());
    primitive.material = static_cast<int>(mesh.mMaterialIndex);
    primitive.node = nodeIndex;
    model.triangleCount += indices.size() / 3;
    // Upload to the GPU: a VAO remembers the vertex layout, the VBO holds the vertices, the EBO the
    // triangle indices. GL_STATIC_DRAW: the data is written once and drawn many times.
    glGenVertexArrays(1, &primitive.vao);
    glGenBuffers(1, &primitive.vbo);
    glGenBuffers(1, &primitive.ebo);
    glBindVertexArray(primitive.vao);
    glBindBuffer(GL_ARRAY_BUFFER, primitive.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
                 vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, primitive.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(unsigned)),
                 indices.data(), GL_STATIC_DRAW);
    const GLsizei stride = floatsPerVertex * sizeof(float);
    // Attribute locations match the model shader: 0 position, 1 normal, 2 uv, 3 tangent.
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(8 * sizeof(float)));
    for (GLuint attribute = 0; attribute < 4; ++attribute) {
        glEnableVertexAttribArray(attribute);
    }
    if (onGpu) {
        struct BoneVertex { int id[4]; float weight[4]; };
        std::vector<BoneVertex> boneData(mesh.mNumVertices);
        for (unsigned vertex = 0; vertex < mesh.mNumVertices; ++vertex) {
            for (int slot = 0; slot < 4; ++slot) {
                boneData[vertex].id[slot] = influences[vertex].id[slot];
                boneData[vertex].weight[slot] = influences[vertex].weight[slot];
            }
        }
        glGenBuffers(1, &primitive.boneVbo);
        glBindBuffer(GL_ARRAY_BUFFER, primitive.boneVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(boneData.size() * sizeof(BoneVertex)),
                     boneData.data(), GL_STATIC_DRAW);
        // The "I" version keeps bone ids as integers (location 4); the weights are floats (location 5).
        glVertexAttribIPointer(4, 4, GL_INT, sizeof(BoneVertex), nullptr);
        glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(BoneVertex),
                              reinterpret_cast<void*>(offsetof(BoneVertex, weight)));
        glEnableVertexAttribArray(4);
        glEnableVertexAttribArray(5);
    }
    glBindVertexArray(0);
    model.primitives.push_back(primitive);
}

// Walks the node tree, baking each node's world transform into its meshes' vertices.
// Recursive. parent: the parent node's world transform. Called by loadModel() on the root node.
void uploadNode(const aiScene& scene, const aiNode& node, const glm::mat4& parent,
                const std::map<const aiNode*, int>& nodePtrIndex, Model& model,
                glm::vec3& boundsMin, glm::vec3& boundsMax, SkinBuild* gpuSkin) {
    // world = parent's world transform * this node's local transform
    const glm::mat4 world = parent * toGlm(node.mTransformation);
    const auto found = nodePtrIndex.find(&node);
    const int nodeIndex = found == nodePtrIndex.end() ? -1 : found->second;
    for (unsigned i = 0; i < node.mNumMeshes; ++i) {
        uploadMesh(scene, *scene.mMeshes[node.mMeshes[i]], world, nodeIndex, model, boundsMin, boundsMax, gpuSkin);
    }
    for (unsigned child = 0; child < node.mNumChildren; ++child) {
        uploadNode(scene, *node.mChildren[child], world, nodePtrIndex, model, boundsMin, boundsMax, gpuSkin);
    }
}

// Number of distinct bones over all skinned meshes.
// Used by loadModel() to decide whether the skeleton fits in the shader's bone array.
std::size_t countBones(const aiScene& scene) {
    std::map<std::string, int> names;
    for (unsigned meshIndex = 0; meshIndex < scene.mNumMeshes; ++meshIndex) {
        for (unsigned boneSlot = 0; boneSlot < scene.mMeshes[meshIndex]->mNumBones; ++boneSlot) names[scene.mMeshes[meshIndex]->mBones[boneSlot]->mName.C_Str()] = 0;
    }
    return names.size();
}

} // namespace

// Called by NavigationDemoGL.cpp for every model file at start-up.
// path: the model file. maxTextureSize: textures larger than this are halved until they fit.
// keepSkin: keep the skeleton for GPU animation (the player and Doom).
// Returns the Model; model.loaded is false if the file could not be read.
Model loadModel(const std::string& path, int maxTextureSize, bool keepSkin) {
    Model model;
    Assimp::Importer importer;
    // Assimp post-processing: drop points and lines, split polygons into triangles, generate smooth
    // normals where missing, compute tangents (for normal mapping), and merge duplicate vertices.
    importer.SetPropertyInteger(AI_CONFIG_PP_SBP_REMOVE, aiPrimitiveType_POINT | aiPrimitiveType_LINE);
    const aiScene* scene = importer.ReadFile(
        path, aiProcess_Triangulate | aiProcess_GenSmoothNormals | aiProcess_CalcTangentSpace |
                  aiProcess_JoinIdenticalVertices | aiProcess_SortByPType);
    if (!scene || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) || !scene->mRootNode) {
        std::printf("Failed to load model %s: %s\n", path.c_str(), importer.GetErrorString());
        return model;
    }

    std::string extension = std::filesystem::u8path(path).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    Loader loader{scene, std::filesystem::u8path(path).parent_path(), maxTextureSize, {}, {}, {}};
    for (unsigned i = 0; i < scene->mNumMaterials; ++i) {
        model.materials.push_back(loader.material(*scene->mMaterials[i], extension == ".obj"));
    }
    // list of loaded texture names, printed by the demo at start-up
    model.textures = std::move(loader.loadedTextures);

    glm::vec3 boundsMin(FLT_MAX);
    glm::vec3 boundsMax(-FLT_MAX);
    const std::size_t boneCount = countBones(*scene);
    std::optional<SkinBuild> gpuSkin;
    std::map<const aiNode*, int> nodePtrIndex;
    if (keepSkin && boneCount > 0 && boneCount <= static_cast<std::size_t>(maxSkinBones)) {
        gpuSkin.emplace(SkinBuild{model, {}, {}});
        collectNodes(*scene->mRootNode, -1, model, nodePtrIndex, &gpuSkin->nodeIndex);
    } else {
        if (keepSkin && boneCount > static_cast<std::size_t>(maxSkinBones)) {
            std::printf("Model %s has %zu bones (> %d): drawn in its rest pose\n", path.c_str(), boneCount,
                        maxSkinBones);
        }
        collectNodes(*scene->mRootNode, -1, model, nodePtrIndex, nullptr);
    }
    uploadNode(*scene, *scene->mRootNode, glm::mat4(1.0F), nodePtrIndex, model, boundsMin, boundsMax,
               gpuSkin ? &*gpuSkin : nullptr);
    model.skinned = gpuSkin.has_value() && !model.bones.empty();
    if (!model.skinned) {
        model.bones.clear();
    }

    model.loaded = !model.primitives.empty();
    if (model.loaded) {
        model.boundsMin = boundsMin;
        model.boundsMax = boundsMax;
        const glm::vec3 dimensions = model.size();
        std::printf("Loaded model %s (%zu parts, %zu tris, size %.2f x %.2f x %.2f%s)\n", path.c_str(),
                    model.primitives.size(), model.triangleCount, dimensions.x, dimensions.y, dimensions.z, model.skinned ? ", GPU skinned" : "");
        if (model.skinned) {
            std::printf("  %zu bones, %zu nodes\n", model.bones.size(), model.nodes.size());
        }
    }
    return model;
}

// Index of the node called `name`, or -1. Used by the demo to find named parts of a model.
int Model::findNode(const std::string& name) const {
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

// True if nodeIndex is ancestorIndex or one of its children / grandchildren: walks up the parents.
bool Model::isNodeOrDescendant(int nodeIndex, int ancestorIndex) const {
    if (nodeIndex < 0 || ancestorIndex < 0) return false;
    int current = nodeIndex;
    while (current >= 0 && current < static_cast<int>(nodes.size())) {
        if (current == ancestorIndex) return true;
        current = nodes[static_cast<std::size_t>(current)].parent;
    }
    return false;
}

// A node's rest-pose transform in model space: its local transform times all its parents'.
glm::mat4 Model::nodeWorldTransform(int nodeIndex) const {
    glm::mat4 transform(1.0F);
    int current = nodeIndex;
    while (current >= 0 && current < static_cast<int>(nodes.size())) {
        const ModelNode& node = nodes[static_cast<std::size_t>(current)];
        transform = node.local * transform;
        current = node.parent;
    }
    return transform;
}

} // namespace sanctum
