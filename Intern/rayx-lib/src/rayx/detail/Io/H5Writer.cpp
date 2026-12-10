#ifdef RAYX_H5_ENABLED

#include "rayx/detail/Io/H5Writer.h"

#include <highfive/highfive.hpp>

#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Io/Logging.h"

// declare user types for HighFive. std::complex<double> needs none: HighFive maps it to the compound {r, i}.
namespace {
inline HighFive::DataType highfive_create_type_EventType() {
    return HighFive::EnumType<rayx::EventType>({
#define X(name, value) {#name, rayx::EventType::name},
        RAYX_EVENT_TYPES(X)
#undef X
    });
}
}  // unnamed namespace
HIGHFIVE_REGISTER_TYPE(rayx::EventType, highfive_create_type_EventType);

namespace rayx {

RayAttrMask readH5Rays(const std::filesystem::path& filepath, Rays& rays, const RayAttrMask attr) {
    RAYX_VERB << "reading rays from " << filepath << " with attribute flags: " << attr;

    rays           = Rays{};
    auto available = RayAttrMask::Empty;

    try {
        auto file = HighFive::File(filepath.string(), HighFive::File::ReadOnly);

        // a file without events holds no attributes at all
        if (!file.exist("rayx") || !file.getGroup("rayx").exist("events")) return available;
        const auto events = file.getGroup("rayx").getGroup("events");

#define X(snake, upper_snake, camel, pascal, type)                                            \
    if (containsAnyOf(attr, RayAttrMask::pascal) && events.exist(#snake)) {                   \
        events.getDataSet(#snake).read(rays.camel);                                           \
        available |= RayAttrMask::pascal;                                                     \
        RAYX_VERB << "read ray attribute: " #snake " (" << rays.camel.size() << " elements)"; \
    }

        RAYX_RAY_ATTRS(X)
#undef X
    } catch (const HighFive::Exception& e) { throw InvalidInputError() << "cannot read rays from h5 " << filepath << ": " << e.what(); }

    if (!rays.isValid()) throw InvalidInputError() << "h5 " << filepath << ": the ray attributes in the file have different lengths";

    return available;
}

std::vector<std::string> readH5ObjectNames(const std::filesystem::path& filepath) {
    RAYX_VERB << "reading element names from " << filepath;

    auto object_names = std::vector<std::string>();

    try {
        auto file = HighFive::File(filepath.string(), HighFive::File::ReadOnly);

        file.getDataSet("/rayx/object_names").read(object_names);
    } catch (const HighFive::Exception& e) { throw InvalidInputError() << "cannot read object names from h5 " << filepath << ": " << e.what(); }

    return object_names;
}

void writeH5(const std::filesystem::path& filepath, const std::vector<std::string>& object_names, const Rays& rays, const RayAttrMask attr,
             const bool overwrite) {
    RAYX_VERB << "write rays to " << filepath << " with attribute flags: " << attr;

    if (rays.size() == 0) {
        RAYX_WARN << "tried to write empty rays to " << filepath << ", skipped";
        return;
    }

    if (!rays.isValid()) throw InvalidInputError() << "cannot write h5 " << filepath << ": the attributes of the rays have different lengths";

    if (!containsAllOf(rays.attrMask(), attr))
        throw InvalidInputError() << "Cannot write rays to output file " << filepath
                                  << " because the rays do not contain all attributes specified in the attribute mask: " << attr
                                  << ". The rays contain the following attributes: " << rays.attrMask();

    try {
        const auto flags = HighFive::File::ReadWrite | HighFive::File::Create | (overwrite ? HighFive::File::Truncate : HighFive::File::Excl);
        auto file        = HighFive::File(filepath.string(), flags);

#define X(snake, upper_snake, camel, pascal, type)                                         \
    RAYX_VERB << "write ray attribute: " #snake " (" << rays.camel.size() << " elements)"; \
    if (containsAnyOf(attr, RayAttrMask::pascal)) file.createDataSet("rayx/events/" #snake, rays.camel);

        RAYX_RAY_ATTRS(X)
#undef X

        // TODO: store RayAttrMask
        file.createDataSet("rayx/num_events", rays.size());
        file.createDataSet("rayx/object_names", object_names);
    } catch (const HighFive::Exception& e) { throw InvalidInputError() << "cannot write rays to h5 " << filepath << ": " << e.what(); }
}

}  // namespace rayx

#endif
