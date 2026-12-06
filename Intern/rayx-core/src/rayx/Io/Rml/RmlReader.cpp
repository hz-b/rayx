#include "rayx/Io/Rml/RmlReader.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <utility>

#include "rayx/Io/Error.h"
#include "rayx/Io/Logging.h"

namespace rayx::detail::rml {

double degToRad(const double degrees) { return degrees * std::numbers::pi / 180.0; }

namespace {

std::string_view trim(std::string_view s) {
    const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}

std::string_view attribute(const rapidxml::xml_node<>* node, const char* name) {
    const auto* attr = node->first_attribute(name);
    return attr ? std::string_view(attr->value(), attr->value_size()) : std::string_view();
}

}  // namespace

bool isEnabled(const rapidxml::xml_node<>* param) {
    const auto enabled = attribute(param, "enabled");
    return !(enabled == "F" || enabled == "false" || enabled == "0");
}

std::string trimmedValue(const rapidxml::xml_node<>* node) { return std::string(trim(std::string_view(node->value(), node->value_size()))); }

ObjectReader::ObjectReader(const rapidxml::xml_node<>* node, std::string name, std::string type, std::filesystem::path rmlFile)
    : m_node(node), m_name(std::move(name)), m_type(std::move(type)), m_rmlFile(std::move(rmlFile)) {}

std::string ObjectReader::describe() const { return m_type + " '" + m_name + "'"; }

const rapidxml::xml_node<>* ObjectReader::find(const std::string_view id) const {
    for (const auto* p = m_node->first_node("param"); p; p = p->next_sibling("param"))
        if (attribute(p, "id") == id) return p;
    return nullptr;
}

const rapidxml::xml_node<>* ObjectReader::require(const std::string_view id) {
    const auto* p = find(id);
    if (!p) fail(id, "is missing");
    m_used.emplace(id);
    return p;
}

bool ObjectReader::has(const std::string_view id) const { return find(id) != nullptr; }

void ObjectReader::fail(const std::string_view id, const std::string_view what) const {
    throw InvalidInputError() << "RAY-UI beamline '" << m_rmlFile.string() << "': " << describe() << ": parameter '" << id << "' " << what;
}

void ObjectReader::failObject(const std::string_view what) const {
    throw InvalidInputError() << "RAY-UI beamline '" << m_rmlFile.string() << "': " << describe() << ": " << what;
}

std::string ObjectReader::text(const std::string_view id) { return trimmedValue(require(id)); }

std::optional<std::string> ObjectReader::optText(const std::string_view id) {
    if (!has(id)) return std::nullopt;
    return text(id);
}

double ObjectReader::parseNumber(const std::string_view id, const std::string_view text) const {
    const auto s = std::string(trim(text));
    if (s.empty()) fail(id, "is empty, expected a number");

    errno         = 0;
    char* end     = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    // ERANGE on underflow still gives a usable (denormal or zero) value; Ray-UI writes such leftovers, e.g. 1.39067e-309
    if (end != s.c_str() + s.size() || (errno == ERANGE && std::isinf(v)) || !std::isfinite(v))
        fail(id, "is '" + s + "', expected a number");
    return v;
}

double ObjectReader::number(const std::string_view id) {
    const auto* p = require(id);
    return parseNumber(id, std::string_view(p->value(), p->value_size()));
}

std::optional<double> ObjectReader::optNumber(const std::string_view id) {
    if (!has(id)) return std::nullopt;
    return number(id);
}

int ObjectReader::integer(const std::string_view id) {
    const double v = number(id);
    if (v != std::floor(v) || std::abs(v) > 1e9) fail(id, "is '" + std::to_string(v) + "', expected a whole number");
    return static_cast<int>(v);
}

std::optional<int> ObjectReader::optInteger(const std::string_view id) {
    if (!has(id)) return std::nullopt;
    return integer(id);
}

glm::dvec3 ObjectReader::vec3(const std::string_view id) {
    const auto* p = require(id);
    glm::dvec3 v;
    const char* names[3] = {"x", "y", "z"};
    for (int i = 0; i < 3; ++i) {
        const auto* c = p->first_node(names[i]);
        if (!c) fail(id, std::string("has no <") + names[i] + "> component");
        v[i] = parseNumber(std::string(id) + "." + names[i], std::string_view(c->value(), c->value_size()));
    }
    return v;
}

const rapidxml::xml_node<>* ObjectReader::node(const std::string_view id) { return require(id); }

void ObjectReader::ignore(const std::string_view id) { m_used.emplace(id); }

void ObjectReader::ignore(std::initializer_list<std::string_view> ids) {
    for (const auto id : ids) ignore(id);
}

std::string ObjectReader::valueForMessage(const rapidxml::xml_node<>* param) const {
    std::string value;
    if (param->first_node()) {
        // a structured parameter: list its components or children by name
        for (const auto* c = param->first_node(); c; c = c->next_sibling()) {
            if (c->type() != rapidxml::node_element) continue;
            if (!value.empty()) value += ", ";
            value += std::string(c->name(), c->name_size()) + "=" + trimmedValue(c);
        }
        if (value.empty()) value = trimmedValue(param);
    } else {
        value = trimmedValue(param);
    }

    std::string result = "'" + value + "'";
    const auto comment = attribute(param, "comment");
    if (!comment.empty()) result += " (" + std::string(comment) + ")";
    return result;
}

void ObjectReader::skip(const std::string_view id, const std::string_view reason) {
    const auto* p = find(id);
    if (!p) return;
    m_used.emplace(id);
    RAYX_VERB << "RAY-UI import: " << describe() << ": skipped parameter '" << id << "' = " << valueForMessage(p) << ": " << reason;
}

void ObjectReader::skipUnless(const std::string_view id, const double neutral, const std::string_view reason) {
    const auto* p = find(id);
    if (!p) return;
    if (number(id) == neutral) return;
    skip(id, reason);
}

void ObjectReader::reportUnused() const {
    for (const auto* p = m_node->first_node("param"); p; p = p->next_sibling("param")) {
        const auto id = attribute(p, "id");
        if (m_used.contains(id) || !isEnabled(p)) continue;
        RAYX_VERB << "RAY-UI import: " << describe() << ": skipped parameter '" << id << "' = " << valueForMessage(p)
                  << ": rayx has no equivalent";
    }
}

}  // namespace rayx::detail::rml
