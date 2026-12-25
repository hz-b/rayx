#include "CromerTable.h"

#include <algorithm>
#include <fstream>

#include "Debug/Debug.h"
#include "Rml/Locate.h"

namespace rayx {

bool CromerTable::load(const char* element, CromerTable* out) {
    std::string elementString = element;
    std::transform(elementString.begin(), elementString.end(), elementString.begin(), [](unsigned char c) { return std::toupper(c); });

    std::filesystem::path f = ResourceHandler::getInstance().getResourcePath(std::filesystem::path("Data") / "CROMER" / (elementString + ".f12"));
    RAYX_VERB << "Loading CromerTable from " << f;
    std::ifstream s(f);

    if (s.fail()) {
        return false;
    }

    std::string line;

    // The description and material metadata occupy two header lines
    for (int i = 0; i < 2; i++) {
        std::getline(s, line);
    }

    // line 3..EOF
    for (uint32_t lineidx = 3; std::getline(s, line); lineidx++) {
        if (line.empty()) {
            continue;
        }

        CromerEntry e{};
#if defined(WIN32)
        if (sscanf_s(line.c_str(), "%le %le %le", &e.m_energy, &e.m_f1, &e.m_f2) != 3) {
#else
        if (sscanf(line.c_str(), "%le %le %le", &e.m_energy, &e.m_f1, &e.m_f2) != 3) {
#endif
            RAYX_WARN << "Failed to parse CromerTable \"" << element << "\", at line " << lineidx << ": \"" << line << "\"";
            return false;
        }
        out->m_Lines.push_back(e);
    }

    out->m_element = element;

    return true;
}

}  // namespace RAYX