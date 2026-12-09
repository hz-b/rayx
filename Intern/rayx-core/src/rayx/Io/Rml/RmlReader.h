/**
 *  @file
 *  @brief Reading the parameters of one object of a RAY-UI beamline file, and keeping track of which ones were used.
 */

#pragma once

#include <filesystem>
#include <glm/glm.hpp>
#include <optional>
#include <rapidxml.hpp>
#include <set>
#include <string>
#include <string_view>

namespace rayx::detail::rml {

/// degrees, as RAY-UI writes angles, to radians, as rayx takes them
double degToRad(double degrees);

/**
 *  The <param> children of one <object> or <group> of an RML file.
 *
 *  Every parameter read through it counts as used. Whatever is not used by the end, reportUnused() names with
 *  RAYX_VERB, so that a user sees what of the file got lost. A parameter that the translation decides to drop on
 *  purpose is either skipped with a reason, skip(), or passed over silently, ignore(), when it carries nothing that
 *  rayx lacks: Ray-UI bookkeeping, or a value that the placement in worldPosition and world*direction already holds.
 *
 *  A parameter that is missing or malformed throws InvalidInputError, naming the object and the parameter.
 */
class ObjectReader {
  public:
    ObjectReader(const rapidxml::xml_node<>* node, std::string name, std::string type, std::filesystem::path rmlFile);

    const std::string& name() const { return m_name; }
    const std::string& type() const { return m_type; }
    const std::filesystem::path& rmlFile() const { return m_rmlFile; }

    /// whether the object has the parameter
    bool has(std::string_view id) const;

    /// the parameter's text, trimmed. throws if it is missing
    std::string text(std::string_view id);
    std::optional<std::string> optText(std::string_view id);

    /// the parameter as a number. throws if it is missing or not a number
    double number(std::string_view id);
    std::optional<double> optNumber(std::string_view id);

    /// the parameter as a whole number, also accepting "2.0". throws if it is missing or not a whole number
    int integer(std::string_view id);
    std::optional<int> optInteger(std::string_view id);

    /// the parameter as the vector of its <x>, <y>, <z> children. throws if one is missing or not a number
    glm::dvec3 vec3(std::string_view id);

    /// the <param> node itself, for parameters with a structure of their own. throws if it is missing
    const rapidxml::xml_node<>* node(std::string_view id);

    /// marks parameters as used without reporting them
    void ignore(std::initializer_list<std::string_view> ids);
    void ignore(std::string_view id);

    /// marks the parameter as used and reports it as skipped, with `reason`. a missing parameter is not reported
    void skip(std::string_view id, std::string_view reason);

    /// reports the parameter as skipped, with `reason`, if it is present and its value is not `neutral`
    void skipUnless(std::string_view id, double neutral, std::string_view reason);

    /// reports with RAYX_VERB every parameter that is neither used, ignored nor skipped, and enabled in Ray-UI
    void reportUnused() const;

    /// throws InvalidInputError naming this object and `id`
    [[noreturn]] void fail(std::string_view id, std::string_view what) const;

    /// throws InvalidInputError naming this object
    [[noreturn]] void failObject(std::string_view what) const;

    /// "Plane Mirror 'M1'", for messages
    std::string describe() const;

  private:
    const rapidxml::xml_node<>* find(std::string_view id) const;
    const rapidxml::xml_node<>* require(std::string_view id);
    double parseNumber(std::string_view id, std::string_view text) const;
    std::string valueForMessage(const rapidxml::xml_node<>* param) const;

    const rapidxml::xml_node<>* m_node;
    std::string m_name;
    std::string m_type;
    std::filesystem::path m_rmlFile;
    std::set<std::string, std::less<>> m_used;
};

/// whether a <param> is enabled in Ray-UI's gui; a parameter that is not, Ray-UI does not use either
bool isEnabled(const rapidxml::xml_node<>* param);

/// the trimmed text of an xml node
std::string trimmedValue(const rapidxml::xml_node<>* node);

}  // namespace rayx::detail::rml
