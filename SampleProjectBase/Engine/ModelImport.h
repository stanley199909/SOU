#pragma once
#include <assimp/scene.h>
#include <cstring>
#include <string>
#include <vector>

// Import-time scene editing, done BEFORE PreTransformVertices merges every node
// into one static mesh (after that the node names are gone).
namespace ModelImport
{
    inline bool IsCollision(const char* name) { return name && std::strncmp(name, "UCX_", 4) == 0; }

    // FBX stores UCX on nodes, not necessarily on aiMesh names. Strip references
    // BEFORE PreTransformVertices merges meshes and loses their node identity.
    inline void StripCollisionNodes(aiNode* node, const aiScene* scene, bool collision = false)
    {
        collision = collision || IsCollision(node->mName.C_Str());
        unsigned count = 0;
        for (unsigned i = 0; i < node->mNumMeshes; ++i)
        {
            const unsigned mesh = node->mMeshes[i];
            if (!collision && !IsCollision(scene->mMeshes[mesh]->mName.C_Str()))
                node->mMeshes[count++] = mesh;
        }
        node->mNumMeshes = count;
        for (unsigned i = 0; i < node->mNumChildren; ++i) StripCollisionNodes(node->mChildren[i], scene, collision);
    }

    // Keep only the meshes inside the named part's subtree (keepOnly = true), or
    // everything except that subtree (keepOnly = false). Prefix match, because the
    // FBX importer may add pivot helper nodes like "Stone_low_$AssimpFbx$_Translation".
    // A part may be several sibling nodes (e.g. a door = leaf + ironwork + backing):
    // a node belongs to the part if its name starts with ANY of the given names.
    inline bool MatchesAny(const char* name, const std::vector<std::string>& partNames)
    {
        for (const std::string& p : partNames)
            if (std::strncmp(name, p.c_str(), p.size()) == 0) return true;
        return false;
    }
    inline void StripByNode(aiNode* node, const std::vector<std::string>& partNames, bool keepOnly, bool inside = false)
    {
        inside = inside || MatchesAny(node->mName.C_Str(), partNames);
        if (inside != keepOnly) node->mNumMeshes = 0;   // drop this node's mesh references
        for (unsigned i = 0; i < node->mNumChildren; ++i) StripByNode(node->mChildren[i], partNames, keepOnly, inside);
    }

    inline void MarkUsed(aiNode* node, std::vector<bool>& used)
    {
        for (unsigned i = 0; i < node->mNumMeshes; ++i) used[node->mMeshes[i]] = true;
        for (unsigned i = 0; i < node->mNumChildren; ++i) MarkUsed(node->mChildren[i], used);
    }
    inline void Remap(aiNode* node, const std::vector<unsigned>& indices)
    {
        for (unsigned i = 0; i < node->mNumMeshes; ++i) node->mMeshes[i] = indices[node->mMeshes[i]];
        for (unsigned i = 0; i < node->mNumChildren; ++i) Remap(node->mChildren[i], indices);
    }

    // Delete meshes no node references any more, and renumber the rest.
    inline void DeleteUnusedMeshes(aiScene* scene)
    {
        std::vector<bool> used(scene->mNumMeshes, false);
        std::vector<unsigned> indices(scene->mNumMeshes);
        MarkUsed(scene->mRootNode, used);
        unsigned count = 0;
        for (unsigned i = 0; i < scene->mNumMeshes; ++i)
        {
            if (used[i]) { indices[i] = count; scene->mMeshes[count++] = scene->mMeshes[i]; }
            else delete scene->mMeshes[i];
        }
        scene->mNumMeshes = count;
        Remap(scene->mRootNode, indices);
    }

    inline void RemoveCollision(aiScene* scene)
    {
        if (!scene || !scene->mRootNode) return;
        StripCollisionNodes(scene->mRootNode, scene);
        DeleteUnusedMeshes(scene);
    }

    inline void FilterByNode(aiScene* scene, const std::vector<std::string>& partNames, bool keepOnly)
    {
        if (!scene || !scene->mRootNode || partNames.empty()) return;
        StripByNode(scene->mRootNode, partNames, keepOnly);
        DeleteUnusedMeshes(scene);
    }

    // Push the named parts DOWN (global -Y, assimp's up axis) by a fraction of their own height.
    // Use: a part whose top face lies exactly on another part's bottom face (two coplanar
    // surfaces = z-fighting). Example: the cottage's dirt slab under the flagstones; in the
    // gaps between the stones both surfaces were drawn at the same depth and flickered.
    // Unit-free (a fraction of the part's own height), so FBX cm / m scale does not matter.
    inline bool FindNode(aiNode* node, const std::string& prefix, aiNode*& out)
    {
        if (std::strncmp(node->mName.C_Str(), prefix.c_str(), prefix.size()) == 0) { out = node; return true; }
        for (unsigned i = 0; i < node->mNumChildren; ++i) if (FindNode(node->mChildren[i], prefix, out)) return true;
        return false;
    }
    inline aiMatrix4x4 GlobalOf(const aiNode* node)
    {
        aiMatrix4x4 g = node->mTransformation;
        for (const aiNode* p = node->mParent; p; p = p->mParent) g = p->mTransformation * g;
        return g;
    }
    inline void HeightRange(const aiScene* scene, const aiNode* node, float& minY, float& maxY)
    {
        const aiMatrix4x4 g = GlobalOf(node);
        for (unsigned i = 0; i < node->mNumMeshes; ++i)
        {
            const aiMesh* m = scene->mMeshes[node->mMeshes[i]];
            for (unsigned v = 0; v < m->mNumVertices; ++v)
            {
                const float y = (g * m->mVertices[v]).y;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
        for (unsigned i = 0; i < node->mNumChildren; ++i) HeightRange(scene, node->mChildren[i], minY, maxY);
    }
    inline void SinkNodes(aiScene* scene, const std::vector<std::string>& partNames, float heightFraction)
    {
        if (!scene || !scene->mRootNode) return;
        for (const std::string& name : partNames)
        {
            aiNode* node = nullptr;
            if (!FindNode(scene->mRootNode, name, node) || !node->mParent) continue;
            const aiMatrix4x4 g = GlobalOf(node);
            float minY = 1e30f, maxY = -1e30f;
            HeightRange(scene, node, minY, maxY);   // the whole subtree (the FBX importer may hang the mesh on a helper child)
            if (minY > maxY) continue;   // no mesh under this node
            aiMatrix4x4 down;
            aiMatrix4x4::Translation(aiVector3D(0.0f, -(maxY - minY) * heightFraction, 0.0f), down);
            aiMatrix4x4 parentInv = GlobalOf(node->mParent);
            parentInv.Inverse();
            node->mTransformation = parentInv * down * g;   // new global = down * old global
        }
    }
}
