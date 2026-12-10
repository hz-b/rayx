#include "rayx/detail/Io/Rml.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <rapidxml.hpp>
#include <string>
#include <system_error>
#include <vector>

#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Io/Logging.h"
#include "rayx/detail/Io/Rml/RmlReader.h"
#include "rayx/detail/Io/Rml/RmlTranslate.h"

namespace rayx {

namespace {

using detail::rml::ObjectReader;

struct ImportState {
    std::filesystem::path file;
    std::vector<model_api::Object> sources;
    std::vector<model_api::Object> elements;
    int skippedObjects = 0;
};

std::string attributeOr(const rapidxml::xml_node<>* node, const char* name, const char* fallback) {
    const auto* attr = node->first_attribute(name);
    return attr ? std::string(attr->value(), attr->value_size()) : std::string(fallback);
}

void importObject(ImportState& state, const rapidxml::xml_node<>* node, const glm::dmat4& parentTransform) {
    const auto* typeAttr = node->first_attribute("type");
    const auto name      = attributeOr(node, "name", "");
    if (!typeAttr) throw InvalidInputError() << "RAY-UI beamline '" << state.file.string() << "': the object '" << name << "' has no type";

    auto reader = ObjectReader(node, name, std::string(typeAttr->value(), typeAttr->value_size()), state.file);

    bool skipped = false;
    if (auto source = detail::rml::translateSource(reader, parentTransform, skipped)) {
        std::visit([&](auto&& s) { state.sources.emplace_back(std::move(s)); }, std::move(*source));
        reader.reportUnused();
        return;
    }
    if (skipped) {
        ++state.skippedObjects;
        return;
    }

    if (auto element = detail::rml::translateElement(reader, parentTransform, skipped)) {
        std::visit([&](auto&& e) { state.elements.emplace_back(std::move(e)); }, std::move(*element));
        reader.reportUnused();
        return;
    }
    ++state.skippedObjects;
    if (!skipped) RAYX_VERB << "RAY-UI import: skipped " << reader.describe() << ": rayx has no object of this type";
}

/**
 *  the objects of a <beamline> or a <group>, in file order. A group's own worldPosition and world*direction place
 *  its children: they map the group's frame to its parent's, and its children are given in the group's frame.
 */
void importCollection(ImportState& state, const rapidxml::xml_node<>* collection, const glm::dmat4& transform) {
    for (const auto* node = collection->first_node(); node; node = node->next_sibling()) {
        if (node->type() != rapidxml::node_element) continue;
        const auto tag = std::string_view(node->name(), node->name_size());

        if (tag == "object") {
            importObject(state, node, transform);
        } else if (tag == "group") {
            auto reader = ObjectReader(node, attributeOr(node, "name", ""), "group", state.file);
            // a group without a placement of its own does not move its children
            const bool placed =
                reader.has("worldPosition") || reader.has("worldXdirection") || reader.has("worldYdirection") || reader.has("worldZdirection");
            const auto groupTransform = placed ? transform * detail::rml::readPlacement(reader) : transform;
            reader.reportUnused();
            importCollection(state, node, groupTransform);
        } else if (tag == "param") {
            // a group's own parameters, read above
        } else {
            RAYX_VERB << "RAY-UI import: skipped <" << tag << "> in <" << std::string_view(collection->name(), collection->name_size())
                      << ">: not an object or group";
        }
    }
}

}  // namespace

model_api::Beamline importRml(const std::filesystem::path& file) {
    RAYX_VERB << "RAY-UI import: reading '" << file.string() << "'";

    // a directory opens as a stream on some platforms and only fails when read, with an exception of the standard library
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error))
        throw InvalidInputError() << "cannot read the RAY-UI beamline '" << file.string() << "': it is not a file";

    std::ifstream in(file, std::ios::binary);
    if (!in) throw InvalidInputError() << "cannot read the RAY-UI beamline '" << file.string() << "'";
    std::vector<char> text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) throw InvalidInputError() << "cannot read the RAY-UI beamline '" << file.string() << "'";
    text.push_back('\0');

    rapidxml::xml_document<> doc;
    try {
        doc.parse<0>(text.data());
    } catch (const rapidxml::parse_error& e) {
        const auto offset = e.where<char>() ? e.where<char>() - text.data() : 0;
        throw InvalidInputError() << "the RAY-UI beamline '" << file.string() << "' is not valid xml: " << e.what() << " at byte " << offset;
    }

    const auto* lab = doc.first_node("lab");
    if (!lab) throw InvalidInputError() << "'" << file.string() << "' is not a RAY-UI beamline: it has no <lab> root element";
    const auto* beamline = lab->first_node("beamline");
    if (!beamline) throw InvalidInputError() << "'" << file.string() << "' is not a RAY-UI beamline: its <lab> has no <beamline>";

    // <version> and <ExtraData> (the drawing settings of Ray-UI's gui) carry nothing for tracing
    if (const auto* version = lab->first_node("version")) RAYX_VERB << "RAY-UI import: file version " << detail::rml::trimmedValue(version);

    ImportState state{.file = file, .sources = {}, .elements = {}, .skippedObjects = 0};
    importCollection(state, beamline, glm::dmat4(1.0));

    model_api::Beamline result;
    result.objects = std::move(state.sources);
    result.objects.insert(result.objects.end(), std::make_move_iterator(state.elements.begin()), std::make_move_iterator(state.elements.end()));

    RAYX_VERB << "RAY-UI import: imported " << result.objects.size() - state.elements.size() << " source(s) and " << state.elements.size()
              << " element(s), skipped " << state.skippedObjects << " object(s)";
    return result;
}

}  // namespace rayx
