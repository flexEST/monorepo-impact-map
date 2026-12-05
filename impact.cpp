#include <deque>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using Text = std::string;

struct Package {
    Text root;
    std::set<Text> checks, consumers;
};

struct Config {
    std::map<Text, Package> packages;
    std::set<Text> global_files, global_dirs;
};

bool label(const Text& value) {
    if (value.empty()) return false;
    for (unsigned char c : value)
        if (!(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') &&
            !(c >= '0' && c <= '9') && Text("@-_.:/").find(c) == Text::npos)
            return false;
    return true;
}

bool valid_path(const Text& path) {
    if (path.empty() || path.front() == '/' || path.back() == '/') return false;
    for (unsigned char c : path)
        if (c < 32 || c > 126 || c == '\\' || c == ':') return false;
    std::size_t start = 0;
    while (true) {
        const auto end = path.find('/', start);
        const auto part = path.substr(start, end == Text::npos ? end : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == Text::npos) return true;
        start = end + 1;
    }
}

void fail(const Text& owner, const Text& explanation) {
    throw std::runtime_error(owner + ": " + explanation);
}

std::vector<Text> split(const Text& line) {
    std::vector<Text> fields;
    std::size_t start = 0;
    while (true) {
        const auto tab = line.find('\t', start);
        fields.push_back(line.substr(start, tab == Text::npos ? tab : tab - start));
        if (tab == Text::npos) return fields;
        start = tab + 1;
    }
}

struct Deferred {
    Text where, op, subject, target;
};

Config read_config(const Text& file) {
    std::ifstream in(file);
    if (!in) fail(file, "cannot read manifest");
    Config config;
    std::vector<Deferred> deferred;
    std::set<Text> roots;
    Text line;
    std::size_t line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        auto fields = split(line);
        auto where = file + ":" + std::to_string(line_no);
        auto& op = fields.front();
        if (op == "package") {
            if (fields.size() != 3 || !label(fields[1]) || !valid_path(fields[2]))
                fail(where, "expected package TAB LABEL TAB REPO_DIRECTORY");
            if (!roots.insert(fields[2]).second) fail(where, "duplicate directory " + fields[2]);
            if (!config.packages.emplace(fields[1], Package{fields[2], {}, {}}).second)
                fail(where, "duplicate package " + fields[1]);
        } else if (op == "depends" || op == "check") {
            if (fields.size() != 3 || !label(fields[1]) || !label(fields[2]))
                fail(where, "expected " + op + " TAB PACKAGE TAB LABEL");
            deferred.push_back({where, op, fields[1], fields[2]});
        } else if (op == "global-file" || op == "global-dir") {
            if (fields.size() != 2 || !valid_path(fields[1])) fail(where, "invalid global path");
            auto& patterns = op == "global-file" ? config.global_files : config.global_dirs;
            if (!patterns.insert(fields[1]).second) fail(where, "duplicate global path " + fields[1]);
        } else {
            fail(where, "unknown manifest directive " + op);
        }
    }
    if (in.bad()) fail(file, "error reading manifest");
    if (config.packages.empty()) fail(file, "declare at least one package");
    for (const auto& entry : deferred) {
        auto subject = config.packages.find(entry.subject);
        if (subject == config.packages.end()) fail(entry.where, "unknown package " + entry.subject);
        if (entry.op == "check") {
            if (!subject->second.checks.insert(entry.target).second)
                fail(entry.where, "duplicate check assignment " + entry.target);
        } else {
            auto target = config.packages.find(entry.target);
            if (target == config.packages.end()) fail(entry.where, "unknown dependency " + entry.target);
            if (!target->second.consumers.insert(entry.subject).second)
                fail(entry.where, "duplicate dependency " + entry.target);
        }
    }
    for (const auto& [name, package] : config.packages)
        if (package.checks.empty()) fail(file, "package has no checks: " + name);
    return config;
}

std::set<Text> read_changes(std::istream& in) {
    std::set<Text> paths;
    Text line;
    std::size_t line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (!valid_path(line)) fail("changes line " + std::to_string(line_no), "invalid repo-relative path");
        paths.insert(line);
    }
    if (in.bad()) fail("changes", "error reading paths");
    return paths;
}

struct Node {
    Text path, via;
};

struct Report {
    std::map<Text, Text> fallback;
    std::map<Text, Node> picked;
    std::set<Text> checks;
};

Report evaluate(const Config& config, const std::set<Text>& changes) {
    Report out;
    std::map<Text, Text> roots;
    for (const auto& [name, p] : config.packages) roots.emplace(p.root, name);
    for (const auto& path : changes) {
        if (config.global_files.count(path)) {
            out.fallback[path] = "global file";
            continue;
        }
        Text owner;
        bool global = false;
        Text prefix = path;
        while (true) {
            if (config.global_dirs.count(prefix)) { global = true; break; }
            auto root = roots.find(prefix);
            if (owner.empty() && root != roots.end()) owner = root->second;
            const auto slash = prefix.rfind('/');
            if (slash == Text::npos) break;
            prefix.resize(slash);
        }
        if (global) {
            out.fallback[path] = "global directory";
            continue;
        }
        if (owner.empty()) out.fallback[path] = "unowned path";
        else out.picked.try_emplace(owner, Node{path, {}});
    }

    if (out.fallback.empty()) {
        // One deterministic shortest explanation per package; cycles are visited once.
        std::deque<Text> queue;
        for (const auto& [name, _] : out.picked) queue.push_back(name);
        while (!queue.empty()) {
            const auto current = queue.front();
            queue.pop_front();
            for (const auto& next : config.packages.at(current).consumers) {
                if (out.picked.try_emplace(next, Node{out.picked.at(current).path, current}).second)
                    queue.push_back(next);
            }
        }
    } else {
        out.picked.clear();
        for (const auto& [name, _] : config.packages) out.picked.emplace(name, Node{});
    }

    for (const auto& [name, _] : out.picked) {
        const auto& checks = config.packages.at(name).checks;
        out.checks.insert(checks.begin(), checks.end());
    }
    return out;
}

Text quoted(const Text& value) {
    // Input paths and labels are restricted to printable ASCII.
    Text result(1, '"');
    for (char c : value) {
        if (c == '"' || c == '\\') result += '\\';
        result += c;
    }
    result += '"';
    return result;
}

std::vector<Text> chain(const Report& report, Text node) {
    std::vector<Text> result;
    while (!node.empty()) {
        result.push_back(node);
        node = report.picked.at(node).via;
    }
    return {result.rbegin(), result.rend()};
}

template <typename Collection>
void json_strings(const Collection& values) {
    bool first = true;
    std::cout << '[';
    for (const auto& value : values) {
        if (!first) std::cout << ',';
        std::cout << quoted(value);
        first = false;
    }
    std::cout << ']';
}

void render_json(const Report& report) {
    std::cout << "{\"mode\":" << quoted(report.fallback.empty() ? "selective" : "full")
              << ",\"fallback\":[";
    bool first = true;
    for (const auto& [path, reason] : report.fallback) {
        if (!first) std::cout << ',';
        std::cout << "{\"path\":" << quoted(path) << ",\"reason\":" << quoted(reason) << '}';
        first = false;
    }
    first = true;
    std::cout << "],\"packages\":[";
    for (const auto& [name, node] : report.picked) {
        if (!first) std::cout << ',';
        std::cout << "{\"name\":" << quoted(name) << ",\"changed_path\":";
        if (node.path.empty()) std::cout << "null,\"chain\":[]";
        else {
            std::cout << quoted(node.path) << ",\"chain\":";
            json_strings(chain(report, name));
        }
        std::cout << '}';
        first = false;
    }
    std::cout << "],\"checks\":";
    json_strings(report.checks);
    std::cout << "}\n";
}

void render_text(const Report& report) {
    std::cout << (report.fallback.empty() ? "Selective" : "Full") << " checks: "
              << report.picked.size() << " packages, " << report.checks.size() << " checks\n";
    for (const auto& [path, reason] : report.fallback)
        std::cout << "  " << reason << ": " << path << '\n';
    for (const auto& [name, node] : report.picked) {
        std::cout << "  " << name;
        if (!node.path.empty()) {
            std::cout << " <= " << node.path << " [";
            bool first = true;
            for (const auto& item : chain(report, name)) {
                if (!first) std::cout << " -> ";
                first = false;
                std::cout << item;
            }
            std::cout << ']';
        }
        std::cout << '\n';
    }
    for (const auto& check : report.checks) std::cout << "  check: " << check << '\n';
}

int main(int argc, char** argv) {
    try {
        Text manifest, changes;
        bool json = false;
        for (int i = 1; i < argc; ++i) {
            Text arg = argv[i];
            if (arg == "--help" || arg == "-h") {
                std::cout << "Usage: impact-map --manifest FILE --changes FILE|- [--json]\n";
                return 0;
            }
            if (arg == "--json") { json = true; continue; }
            if (arg != "--manifest" && arg != "--changes") fail("option", "unknown " + arg);
            if (++i == argc) fail("option", "missing value for " + arg);
            auto& target = arg == "--manifest" ? manifest : changes;
            if (!target.empty()) fail("option", "repeated " + arg);
            target = argv[i];
        }
        if (manifest.empty() || changes.empty()) fail("option", "--manifest and --changes are required");
        const auto config = read_config(manifest);
        std::set<Text> paths;
        if (changes == "-") paths = read_changes(std::cin);
        else {
            std::ifstream in(changes);
            if (!in) fail(changes, "cannot read change list");
            paths = read_changes(in);
        }
        const auto report = evaluate(config, paths);
        if (json) render_json(report); else render_text(report);
        return 0;
    } catch (const std::runtime_error& error) {
        std::cerr << "impact-map: " << error.what() << '\n';
        return 2;
    }
}
