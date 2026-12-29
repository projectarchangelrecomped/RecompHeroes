// Reads the lists of names (names.hpp says which).
#include "names.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace hr {
namespace {

// The hexadecimal number at `at`, which moves past it.
uint32_t TakeAddress(const std::string& line, size_t* at) {
    char* end = nullptr;
    const uint32_t v = uint32_t(std::strtoul(line.c_str() + *at, &end, 16));
    *at = size_t(end - line.c_str());
    return v;
}

std::string TakeWord(const std::string& line, size_t* at) {
    const size_t from = line.find_first_not_of(' ', *at);
    if (from == std::string::npos) {
        *at = line.size();
        return {};
    }
    *at = std::min(line.find(' ', from), line.size());
    return line.substr(from, *at - from);
}

bool TakeLine(std::ifstream& in, std::string* line) {
    if (!std::getline(in, *line))
        return false;
    while (!line->empty() && (line->back() == '\r' || line->back() == ' '))
        line->pop_back();
    return true;
}

}  // namespace

// "@file start-end", then " ADDRESS Class::method" (".method": the class of the line above), and
// "D ADDRESS section name" for data.
void Names::LoadKnown(const std::filesystem::path& list, uint32_t base) {
    std::ifstream in(list);
    std::string line, class_name;
    while (TakeLine(in, &line)) {
        if (line.size() < 3 || line[0] == '#' || line[0] == '~')
            continue;
        size_t at = 1;
        if (line[0] == '@') {
            const std::string file = TakeWord(line, &at);
            const uint32_t start = TakeAddress(line, &at);
            ++at;  // skip the separator between the two addresses
            const uint32_t end = TakeAddress(line, &at);
            files_[base + start] = {base + end, file};
        } else if (line[0] == 'D') {
            const uint32_t address = TakeAddress(line, &at);
            TakeWord(line, &at);  // section
            data_[base + address] = {base + address + 1, TakeWord(line, &at)};
        } else if (line[0] == ' ') {
            const uint32_t address = TakeAddress(line, &at);
            std::string name = TakeWord(line, &at);
            if (name[0] == '.')
                name = class_name + "::" + name.substr(1);
            else
                class_name = name.substr(0, name.rfind("::"));
            functions_[base + address] = name;
        }
    }
}

// "ADDRESS Name  what it is", or "ADDRESS+SIZE Name  what it is" for an object with fields.
void Names::LoadOwn(const std::filesystem::path& list) {
    std::ifstream in(list);
    std::string line;
    while (TakeLine(in, &line)) {
        if (line.empty() || line[0] == '#')
            continue;
        size_t at = 0;
        const uint32_t address = TakeAddress(line, &at);
        const uint32_t size = line[at] == '+' ? TakeAddress(line, &++at) : 1;
        const std::string name = TakeWord(line, &at);
        const size_t text = line.find_first_not_of(' ', at);
        functions_[address] = name;
        data_[address] = {address + size, name};
        if (text != std::string::npos)
            descriptions_[address] = line.substr(text);
    }
}

std::string Names::Function(uint32_t address) const {
    const auto it = functions_.find(address);
    return it == functions_.end() ? std::string() : it->second;
}

std::string Names::Description(uint32_t address) const {
    const auto it = descriptions_.find(address);
    return it == descriptions_.end() ? std::string() : it->second;
}

std::string Names::SourceFile(uint32_t address) const {
    auto it = files_.upper_bound(address);
    if (it == files_.begin() || address >= (--it)->second.end)
        return {};
    return it->second.text;
}

std::string Names::Data(uint32_t address) const {
    auto it = data_.upper_bound(address);
    if (it == data_.begin() || address >= (--it)->second.end)
        return {};
    if (address == it->first)
        return it->second.text;
    char offset[16];
    std::snprintf(offset, sizeof(offset), " + 0x%X", address - it->first);
    return it->second.text + offset;
}

}  // namespace hr
