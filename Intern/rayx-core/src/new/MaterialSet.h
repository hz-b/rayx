#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "Error.h"
#include "model_common.h"

/**
 *  where the refractive indices come from. a material set answers "what is the refractive index of
 *  'Au' at this energy", and is handed to a trace through model_api::TraceParams::materialSets.
 */
namespace rayx::common {

// TODO: what happens if there is only 1 energy for a material? will the binrary search during trace find it?
/**
 *  thread-safe. the functions passed in must be thread-safe themselves.
 *  a set constructed from a map keeps its materials in the cache only.
 */
class MaterialSet {
  public:
    MaterialSet(std::function<bool(std::string_view)> hasMaterial, std::function<std::vector<std::string>()> listMaterials,
                std::function<MaterialSetEntry(std::string_view)> getMaterial)
        : m_listMaterials(std::move(listMaterials)), m_hasMaterial(std::move(hasMaterial)), m_getMaterial(std::move(getMaterial)) {}

    /// the materials go straight into the cache, so they are held in memory only once. no functions are needed.
    MaterialSet(std::map<std::string, MaterialSetEntry> materials) {
        m_cache.merge(materials);  // moves the map nodes, the tables are not copied
    }

    // not movable because of the mutex. material sets are shared via std::shared_ptr anyway.
    MaterialSet(const MaterialSet&) = delete;
    MaterialSet(MaterialSet&&)      = delete;

    MaterialSet& operator=(const MaterialSet&) = delete;
    MaterialSet& operator=(MaterialSet&&)      = delete;

    std::vector<std::string> listMaterials() const {
        if (m_listMaterials) return m_listMaterials();

        // constructed from a map: all materials are in the cache
        std::lock_guard lock(m_mutex);
        std::vector<std::string> result;
        result.reserve(m_cache.size());
        for (const auto& [name, _] : m_cache) result.push_back(name);
        return result;
    }

    bool hasMaterial(std::string_view material) const {
        {
            std::lock_guard lock(m_mutex);
            if (m_cache.contains(material)) return true;
        }
        return m_hasMaterial && m_hasMaterial(material);
    }

    /// the returned reference stays valid as long as this material set exists
    const MaterialSetEntry& getMaterial(std::string_view material) const {
        {
            std::lock_guard lock(m_mutex);
            if (auto it = m_cache.find(material); it != m_cache.end()) return it->second;
        }

        if (!m_getMaterial) throw InvalidInputError() << "material not found: '" << material << "'";

        // load outside the lock: it may be slow, or call into python and wait for the GIL while another thread holds it
        auto entry = m_getMaterial(material);

        std::lock_guard lock(m_mutex);
        // if another thread loaded the same material in the meantime, its entry is kept and ours is dropped
        return m_cache.try_emplace(std::string(material), std::move(entry)).first->second;
    }

  private:
    std::function<std::vector<std::string>()> m_listMaterials;
    std::function<bool(std::string_view)> m_hasMaterial;
    std::function<MaterialSetEntry(std::string_view)> m_getMaterial;

    // std::less<> allows lookups with std::string_view, without constructing a std::string
    mutable std::map<std::string, MaterialSetEntry, std::less<>> m_cache;  // holds all materials if constructed from a map
    mutable std::mutex m_mutex;
};

enum class BuiltinMaterialSetTag {
    Palik,
    Cromer,
    Molec,
    Nff,
};

// TODO: implement material set loading for each built-in type
// TODO: builtin material sets must be singletons
std::shared_ptr<MaterialSet> getBuiltinMaterialSet(BuiltinMaterialSetTag tag);

}  // namespace rayx::common
