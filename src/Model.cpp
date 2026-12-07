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

constexpr int floatsPerVertex = 12;

glm::mat4 toGlm(const aiMatrix4x4& m) {
    // Assimp matrices are row-major; glm is column-major.
    return glm::transpose(glm::mat4(m.a1, m.a2, m.a3, m.a4, m.b1, m.b2, m.b3, m.b4,
                                    m.c1, m.c2, m.c3, m.c4, m.d1, m.d2, m.d3, m.d4));
}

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
        int w = 0;
        int h = 0;
        const GLuint id = loadTexture(file.c_str(), srgb, true, maxTextureSize, &w, &h);
        cache[key] = id;
        const std::string fname = std::filesystem::u8path(file).filename().string();
        if (id != 0 && seenTextures.emplace(fname, true).second) {
            char buf[256]{};
            std::snprintf(buf, sizeof(buf), "%s (%dx%d)", fname.c_str(), w, h);
            loadedTextures.emplace_back(buf);
        }
        return id;
    }

    GLuint firstTexture(const aiMaterial& material, std::initializer_list<aiTextureType> types, bool srgb) {
        for (aiTextureType type : types) {
            if (const GLuint id = texture(material, type, srgb)) {
                return id;
            }
        }
        return 0;
    }

    ModelMaterial material(const aiMaterial& m, bool isObj) {
        ModelMaterial out;
        out.baseColorMap = firstTexture(m, {aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE}, true);
        // glTF metallic-roughness map (roughness in G).
        out.metallicRoughnessMap = firstTexture(m, {aiTextureType_DIFFUSE_ROUGHNESS, aiTextureType_UNKNOWN}, false);
        // OBJ files usually put their normal map in "map_bump", which Assimp reports as HEIGHT.
        out.normalMap = isObj ? firstTexture(m, {aiTextureType_NORMALS, aiTextureType_HEIGHT}, false)
                              : texture(m, aiTextureType_NORMALS, false);

        aiColor4D color(1.0F, 1.0F, 1.0F, 1.0F);
        float glossiness = 0.0F;
        float roughness = 0.0F;
        float shininess = 0.0F;
        if (m.Get(AI_MATKEY_GLOSSINESS_FACTOR, glossiness) == AI_SUCCESS) {
            // Older Sketchfab exports (the magic ring) use KHR_materials_pbrSpecularGlossiness.
            m.Get(AI_MATKEY_COLOR_DIFFUSE, color);
            out.roughnessFactor = 1.0F - glossiness;
        } else {
            if (m.Get(AI_MATKEY_BASE_COLOR, color) != AI_SUCCESS) {
                m.Get(AI_MATKEY_COLOR_DIFFUSE, color);
            }
            if (m.Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS) {
                out.roughnessFactor = roughness;
            } else if (m.Get(AI_MATKEY_SHININESS, shininess) == AI_SUCCESS && shininess > 0.0F) {
                out.roughnessFactor = std::sqrt(2.0F / (shininess + 2.0F)); // Phong exponent -> roughness
            } else {
                out.roughnessFactor = 0.8F;
            }
        }
        out.baseColorFactor = {color.r, color.g, color.b, color.a};

        aiString alphaMode;
        float opacity = 1.0F;
        if (m.Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) == AI_SUCCESS) {
            const std::string mode = alphaMode.C_Str();
            out.alphaMode = mode == "BLEND" ? AlphaMode::Blend : mode == "MASK" ? AlphaMode::Mask : AlphaMode::Opaque;
            m.Get(AI_MATKEY_GLTF_ALPHACUTOFF, out.alphaCutoff);
        } else if (m.Get(AI_MATKEY_OPACITY, opacity) == AI_SUCCESS && opacity < 0.999F) {
            out.alphaMode = AlphaMode::Blend;
            out.baseColorFactor.a *= opacity;
        }
        int twoSided = 0;
        out.doubleSided = m.Get(AI_MATKEY_TWOSIDED, twoSided) == AI_SUCCESS && twoSided != 0;
        return out;
    }
};

// World transform of a node in the scene's rest pose (its parents' transforms included).
glm::mat4 nodeWorld(const aiNode* node) {
    glm::mat4 m(1.0F);
    for (; node != nullptr; node = node->mParent) {
        m = toGlm(node->mTransformation) * m;
    }
    return m;
}

// Per-vertex rest-pose transforms of a skinned mesh: for each vertex, the weighted sum of
// (bone node's rest world transform * bone offset (inverse bind) matrix). This is what a GPU
// skinning shader computes with the rest pose, done once at load time. glTF ignores a
// skinned mesh's own node transform, so its vertices only make sense this way. Vertices
// without weights keep `world`.
std::vector<glm::mat4> restPoseSkin(const aiScene& scene, const aiMesh& mesh, const glm::mat4& world) {
    std::vector<glm::mat4> skin(mesh.mNumVertices, glm::mat4(0.0F));
    std::vector<float> weightSum(mesh.mNumVertices, 0.0F);
    for (unsigned b = 0; b < mesh.mNumBones; ++b) {
        const aiBone& bone = *mesh.mBones[b];
        const aiNode* node = scene.mRootNode->FindNode(bone.mName);
        if (node == nullptr) continue;
        const glm::mat4 boneMatrix = nodeWorld(node) * toGlm(bone.mOffsetMatrix);
        for (unsigned w = 0; w < bone.mNumWeights; ++w) {
            const aiVertexWeight& vw = bone.mWeights[w];
            if (vw.mVertexId >= mesh.mNumVertices || vw.mWeight <= 0.0F) continue;
            skin[vw.mVertexId] += boneMatrix * vw.mWeight;
            weightSum[vw.mVertexId] += vw.mWeight;
        }
    }
    for (unsigned v = 0; v < mesh.mNumVertices; ++v) {
        skin[v] = weightSum[v] > 0.0F ? skin[v] * (1.0F / weightSum[v]) : world;
    }
    return skin;
}

// Collects the bones of a GPU-skinned model across its meshes (one list, keyed by name).
struct SkinBuild {
    Model& model;
    std::map<std::string, int> nodeIndex;
    std::map<std::string, int> boneIndex;

    int bone(const aiBone& b) {
        const std::string name = b.mName.C_Str();
        const auto found = boneIndex.find(name);
        if (found != boneIndex.end()) return found->second;
        const auto node = nodeIndex.find(name);
        model.bones.push_back({name, node == nodeIndex.end() ? -1 : node->second, toGlm(b.mOffsetMatrix)});
        const int index = static_cast<int>(model.bones.size()) - 1;
        boneIndex.emplace(name, index);
        return index;
    }
};

// Stores the scene tree parents first, for the animator and static subtree transforms.
void collectNodes(const aiNode& node, int parent, Model& model, std::map<const aiNode*, int>& nodePtrIndex,
                  std::map<std::string, int>* nodeNameIndex) {
    const int index = static_cast<int>(model.nodes.size());
    model.nodes.push_back({node.mName.C_Str(), parent, toGlm(node.mTransformation)});
    nodePtrIndex.emplace(&node, index);
    if (nodeNameIndex) nodeNameIndex->emplace(node.mName.C_Str(), index);
    for (unsigned c = 0; c < node.mNumChildren; ++c) {
        collectNodes(*node.mChildren[c], index, model, nodePtrIndex, nodeNameIndex);
    }
}

// Per-vertex bone influences (up to 4, largest first, weights summing to 1).
struct Influences {
    int id[4]{0, 0, 0, 0};
    float weight[4]{0.0F, 0.0F, 0.0F, 0.0F};

    void add(int bone, float w) {
        for (int k = 0; k < 4; ++k) {
            if (w > weight[k]) {
                for (int m = 3; m > k; --m) { id[m] = id[m - 1]; weight[m] = weight[m - 1]; }
                id[k] = bone; weight[k] = w;
                return;
            }
        }
    }
};

void uploadMesh(const aiScene& scene, const aiMesh& mesh, const glm::mat4& world, int nodeIndex, Model& model,
                glm::vec3& boundsMin, glm::vec3& boundsMax, SkinBuild* gpuSkin) {
    const bool skinned = mesh.HasBones();
    const bool onGpu = skinned && gpuSkin != nullptr;
    // The rest pose gives the bounds (and, when not skinned on the GPU, the vertices).
    const std::vector<glm::mat4> skin = skinned ? restPoseSkin(scene, mesh, world) : std::vector<glm::mat4>{};
    const glm::mat4& firstTransform = skinned && !skin.empty() ? skin[0] : world;
    const bool mirrored = glm::determinant(glm::mat3(firstTransform)) < 0.0F;

    std::vector<Influences> influences;
    std::vector<glm::mat4> unweighted; // GPU skin: bind-space transform for vertices without weights
    if (onGpu) {
        influences.resize(mesh.mNumVertices);
        int firstBone = -1;
        glm::mat4 firstBoneRest(1.0F);
        for (unsigned b = 0; b < mesh.mNumBones; ++b) {
            const aiBone& bone = *mesh.mBones[b];
            const int id = gpuSkin->bone(bone);
            if (firstBone < 0) {
                firstBone = id;
                const aiNode* node = scene.mRootNode->FindNode(bone.mName);
                firstBoneRest = (node ? nodeWorld(node) : glm::mat4(1.0F)) * toGlm(bone.mOffsetMatrix);
            }
            for (unsigned w = 0; w < bone.mNumWeights; ++w) {
                const aiVertexWeight& vw = bone.mWeights[w];
                if (vw.mVertexId < mesh.mNumVertices && vw.mWeight > 0.0F) influences[vw.mVertexId].add(id, vw.mWeight);
            }
        }
        // A vertex without weights follows the mesh's first bone, pre-transformed so that it
        // lands where `world` puts it in the rest pose.
        const glm::mat4 toBind = glm::inverse(firstBoneRest) * world;
        unweighted.assign(mesh.mNumVertices, glm::mat4(1.0F));
        for (unsigned v = 0; v < mesh.mNumVertices; ++v) {
            Influences& in = influences[v];
            const float sum = in.weight[0] + in.weight[1] + in.weight[2] + in.weight[3];
            if (sum > 0.0F) {
                for (float& w : in.weight) w /= sum;
            } else {
                in = Influences{};
                in.id[0] = std::max(firstBone, 0);
                in.weight[0] = 1.0F;
                unweighted[v] = toBind;
            }
        }
    }

    std::vector<float> vertices(static_cast<std::size_t>(mesh.mNumVertices) * floatsPerVertex, 0.0F);
    for (unsigned v = 0; v < mesh.mNumVertices; ++v) {
        float* out = &vertices[static_cast<std::size_t>(v) * floatsPerVertex];
        const glm::mat4& rest = skinned ? skin[v] : world;
        const aiVector3D& p = mesh.mVertices[v];
        const glm::vec3 restPos = glm::vec3(rest * glm::vec4(p.x, p.y, p.z, 1.0F));
        boundsMin = glm::min(boundsMin, restPos);
        boundsMax = glm::max(boundsMax, restPos);
        // GPU skin: keep bind-space data (the shader applies the bones).
        const glm::mat4& transform = onGpu ? unweighted[v] : rest;
        const glm::mat3 linear(transform);
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));
        const glm::vec3 pos = glm::vec3(transform * glm::vec4(p.x, p.y, p.z, 1.0F));
        out[0] = pos.x; out[1] = pos.y; out[2] = pos.z;

        glm::vec3 normal(0.0F, 1.0F, 0.0F);
        if (mesh.HasNormals()) {
            const aiVector3D& n = mesh.mNormals[v];
            normal = glm::normalize(normalMatrix * glm::vec3(n.x, n.y, n.z));
        }
        out[3] = normal.x; out[4] = normal.y; out[5] = normal.z;

        if (mesh.HasTextureCoords(0)) {
            out[6] = mesh.mTextureCoords[0][v].x;
            out[7] = mesh.mTextureCoords[0][v].y;
        }

        // A zero tangent tells the shader to skip normal mapping for this vertex.
        if (mesh.HasTangentsAndBitangents()) {
            const aiVector3D& t = mesh.mTangents[v];
            const aiVector3D& b = mesh.mBitangents[v];
            const glm::vec3 tangent = linear * glm::vec3(t.x, t.y, t.z);
            const glm::vec3 bitangent = linear * glm::vec3(b.x, b.y, b.z);
            if (glm::dot(tangent, tangent) > 1e-12F) {
                const glm::vec3 unit = glm::normalize(tangent);
                out[8] = unit.x; out[9] = unit.y; out[10] = unit.z;
                // The shader rebuilds the bitangent as cross(N, T) * w.
                out[11] = glm::dot(glm::cross(normal, unit), bitangent) < 0.0F ? -1.0F : 1.0F;
            }
        }
    }

    std::vector<unsigned> indices;
    indices.reserve(static_cast<std::size_t>(mesh.mNumFaces) * 3);
    for (unsigned f = 0; f < mesh.mNumFaces; ++f) {
        const aiFace& face = mesh.mFaces[f];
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

    ModelPrimitive out;
    out.indexCount = static_cast<GLsizei>(indices.size());
    out.material = static_cast<int>(mesh.mMaterialIndex);
    out.node = nodeIndex;
    model.triangleCount += indices.size() / 3;
    glGenVertexArrays(1, &out.vao);
    glGenBuffers(1, &out.vbo);
    glGenBuffers(1, &out.ebo);
    glBindVertexArray(out.vao);
    glBindBuffer(GL_ARRAY_BUFFER, out.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
                 vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, out.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(unsigned)),
                 indices.data(), GL_STATIC_DRAW);
    const GLsizei stride = floatsPerVertex * sizeof(float);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(8 * sizeof(float)));
    for (GLuint a = 0; a < 4; ++a) {
        glEnableVertexAttribArray(a);
    }
    if (onGpu) {
        struct BoneVertex { int id[4]; float weight[4]; };
        std::vector<BoneVertex> boneData(mesh.mNumVertices);
        for (unsigned v = 0; v < mesh.mNumVertices; ++v) {
            for (int k = 0; k < 4; ++k) {
                boneData[v].id[k] = influences[v].id[k];
                boneData[v].weight[k] = influences[v].weight[k];
            }
        }
        glGenBuffers(1, &out.boneVbo);
        glBindBuffer(GL_ARRAY_BUFFER, out.boneVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(boneData.size() * sizeof(BoneVertex)),
                     boneData.data(), GL_STATIC_DRAW);
        glVertexAttribIPointer(4, 4, GL_INT, sizeof(BoneVertex), nullptr);
        glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(BoneVertex),
                              reinterpret_cast<void*>(offsetof(BoneVertex, weight)));
        glEnableVertexAttribArray(4);
        glEnableVertexAttribArray(5);
    }
    glBindVertexArray(0);
    model.primitives.push_back(out);
}

// Walks the node tree, baking each node's world transform into its meshes' vertices.
void uploadNode(const aiScene& scene, const aiNode& node, const glm::mat4& parent,
                const std::map<const aiNode*, int>& nodePtrIndex, Model& model,
                glm::vec3& boundsMin, glm::vec3& boundsMax, SkinBuild* gpuSkin) {
    const glm::mat4 world = parent * toGlm(node.mTransformation);
    const auto found = nodePtrIndex.find(&node);
    const int nodeIndex = found == nodePtrIndex.end() ? -1 : found->second;
    for (unsigned i = 0; i < node.mNumMeshes; ++i) {
        uploadMesh(scene, *scene.mMeshes[node.mMeshes[i]], world, nodeIndex, model, boundsMin, boundsMax, gpuSkin);
    }
    for (unsigned c = 0; c < node.mNumChildren; ++c) {
        uploadNode(scene, *node.mChildren[c], world, nodePtrIndex, model, boundsMin, boundsMax, gpuSkin);
    }
}

// Number of distinct bones over all skinned meshes.
std::size_t countBones(const aiScene& scene) {
    std::map<std::string, int> names;
    for (unsigned m = 0; m < scene.mNumMeshes; ++m) {
        for (unsigned b = 0; b < scene.mMeshes[m]->mNumBones; ++b) names[scene.mMeshes[m]->mBones[b]->mName.C_Str()] = 0;
    }
    return names.size();
}

} // namespace

Model loadModel(const std::string& path, int maxTextureSize, bool keepSkin) {
    Model model;
    Assimp::Importer importer;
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
        const glm::vec3 s = model.size();
        std::printf("Loaded model %s (%zu parts, %zu tris, size %.2f x %.2f x %.2f%s)\n", path.c_str(),
                    model.primitives.size(), model.triangleCount, s.x, s.y, s.z, model.skinned ? ", GPU skinned" : "");
        if (model.skinned) {
            std::printf("  %zu bones, %zu nodes\n", model.bones.size(), model.nodes.size());
        }
    }
    return model;
}

int Model::findNode(const std::string& name) const {
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

bool Model::isNodeOrDescendant(int nodeIndex, int ancestorIndex) const {
    if (nodeIndex < 0 || ancestorIndex < 0) return false;
    int cur = nodeIndex;
    while (cur >= 0 && cur < static_cast<int>(nodes.size())) {
        if (cur == ancestorIndex) return true;
        cur = nodes[static_cast<std::size_t>(cur)].parent;
    }
    return false;
}

glm::mat4 Model::nodeWorldTransform(int nodeIndex) const {
    glm::mat4 m(1.0F);
    int cur = nodeIndex;
    while (cur >= 0 && cur < static_cast<int>(nodes.size())) {
        const ModelNode& n = nodes[static_cast<std::size_t>(cur)];
        m = n.local * m;
        cur = n.parent;
    }
    return m;
}

} // namespace sanctum
