#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <sys/ioctl.h>
#include <unistd.h>
#include <vector>

#include <ftxui/component/component.hpp>
#include <ftxui/component/component_options.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/terminal.hpp>

#if defined(__x86_64__) || defined(__i386__)
  #include <cpuid.h>
  #define COREFVIEW_X86 1
#else
  #define COREFVIEW_X86 0
#endif

namespace fs = std::filesystem;
using namespace ftxui;

namespace {

// CoreView's palette: deep navy surfaces with restrained, category-based accents.
const Color kBackground = Color::RGB(13, 18, 26);
const Color kSurface = Color::RGB(23, 32, 45);
const Color kSurfaceRaised = Color::RGB(31, 43, 58);
const Color kBorder = Color::RGB(52, 68, 86);
const Color kText = Color::RGB(235, 242, 249);
const Color kMuted = Color::RGB(145, 164, 185);
const Color kCyan = Color::RGB(82, 211, 226);
const Color kBlue = Color::RGB(104, 164, 255);
const Color kGreen = Color::RGB(91, 215, 151);
const Color kPurple = Color::RGB(183, 151, 255);
const Color kOrange = Color::RGB(246, 185, 92);
const Color kRed = Color::RGB(247, 111, 131);

constexpr std::array<const char*, 6> kPages = {
    "Advanced ISA", "Power & Frequency", "Security",
    "Topology & Cache", "Thermals", "Other Capabilities"
};

const std::array<Color, 6> kPageColors = {
    kCyan, kPurple, kGreen, kOrange, kRed, kBlue
};

struct CpuFeature {
    std::string name;
    std::string group;
    bool supported = false;
    bool os_state_relevant = false;
    bool os_enabled = true;
};

struct CpuInfo {
    std::string model = "Unknown CPU";
    std::string vendor = "N/A";
    std::string family = "N/A";
    std::string model_id = "N/A";
    std::string stepping = "N/A";
    std::string microcode = "N/A";
    std::string flags;
    int logical_cpus = 0;
    int physical_cores = 0;
    int sockets = 0;
    std::string architecture = "N/A";
    std::string max_frequency = "N/A";
    std::string current_frequency = "N/A";
    std::string current_temperature = "Not exposed";
    std::string governor = "N/A";
    std::string scaling_driver = "N/A";
    std::vector<int> logical_cpu_ids;
    std::string l1_cache = "N/A";
    std::string l2_cache = "N/A";
    std::string l3_cache = "N/A";
    std::string cache_line = "N/A";
    std::vector<CpuFeature> features;
};

std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::string read_file(const fs::path& path) {
    std::ifstream input(path);
    if (!input) return {};
    std::ostringstream output;
    output << input.rdbuf();
    return trim(output.str());
}

std::vector<fs::path> list_directory(const fs::path& path) {
    std::vector<fs::path> result;
    std::error_code error;
    fs::directory_iterator it(path, error);
    const fs::directory_iterator end;
    while (!error && it != end) {
        result.push_back(it->path());
        it.increment(error);
    }
    return result;
}

std::map<std::string, std::string> parse_cpuinfo() {
    std::map<std::string, std::string> fields;
    std::ifstream input("/proc/cpuinfo");
    std::string line;
    while (std::getline(input, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const auto key = trim(line.substr(0, colon));
        const auto value = trim(line.substr(colon + 1));
        if (!fields.contains(key) && !value.empty()) fields[key] = value;
    }
    return fields;
}

std::set<std::string> parse_flags(const std::string& flags) {
    std::istringstream input(flags);
    std::set<std::string> result;
    std::string flag;
    while (input >> flag) result.insert(flag);
    return result;
}

std::string human_khz(const std::string& value) {
    if (value.empty()) return "Not exposed";
    try {
        std::ostringstream output;
        output << (std::stoll(value) / 1000) << " MHz";
        return output.str();
    } catch (...) {
        return value;
    }
}

#if COREFVIEW_X86
struct Registers { unsigned a = 0, b = 0, c = 0, d = 0; };

Registers cpuid(unsigned leaf, unsigned subleaf = 0) {
    Registers registers;
    __cpuid_count(leaf, subleaf, registers.a, registers.b, registers.c, registers.d);
    return registers;
}

bool cpuid_bit(unsigned leaf, unsigned subleaf, char reg, unsigned bit) {
    const unsigned max_basic = __get_cpuid_max(0, nullptr);
    const unsigned max_extended = __get_cpuid_max(0x80000000u, nullptr);
    if ((leaf & 0x80000000u) ? max_extended < leaf : max_basic < leaf) return false;
    if (leaf == 7 && subleaf > cpuid(7, 0).a) return false;
    const auto value = cpuid(leaf, subleaf);
    unsigned word = 0;
    switch (reg) {
        case 'a': word = value.a; break;
        case 'b': word = value.b; break;
        case 'c': word = value.c; break;
        case 'd': word = value.d; break;
        default: return false;
    }
    return (word & (1u << bit)) != 0;
}

unsigned long long read_xcr0() {
    unsigned eax = 0;
    unsigned edx = 0;
    __asm__ volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return (static_cast<unsigned long long>(edx) << 32) | eax;
}

bool avx_os_state_enabled() {
    // XGETBV is only executed after confirming OSXSAVE, avoiding #UD.
    if (!cpuid_bit(1, 0, 'c', 27) || !cpuid_bit(1, 0, 'c', 28)) return false;
    return (read_xcr0() & 0x6) == 0x6;
}

bool avx512_os_state_enabled() {
    if (!avx_os_state_enabled()) return false;
    return (read_xcr0() & 0xE6) == 0xE6;
}
#endif

std::vector<CpuFeature> detect_features() {
    std::vector<CpuFeature> result;
    auto add = [&](std::string name, std::string group, bool supported,
                   bool os_state_relevant = false, bool os_enabled = true) {
        result.push_back({std::move(name), std::move(group), supported,
                          os_state_relevant, os_enabled});
    };
#if COREFVIEW_X86
    const bool avx_os = avx_os_state_enabled();
    const bool avx512_os = avx512_os_state_enabled();
    add("MMX", "Vector", cpuid_bit(1, 0, 'd', 23));
    add("SSE", "Vector", cpuid_bit(1, 0, 'd', 25));
    add("SSE2", "Vector", cpuid_bit(1, 0, 'd', 26));
    add("SSE3", "Vector", cpuid_bit(1, 0, 'c', 0));
    add("SSSE3", "Vector", cpuid_bit(1, 0, 'c', 9));
    add("SSE4.1", "Vector", cpuid_bit(1, 0, 'c', 19));
    add("SSE4.2", "Vector", cpuid_bit(1, 0, 'c', 20));
    add("AVX", "Vector", cpuid_bit(1, 0, 'c', 28), true, avx_os);
    add("AVX2", "Vector", cpuid_bit(7, 0, 'b', 5), true, avx_os);
    add("AVX-VNNI", "Vector", cpuid_bit(7, 1, 'a', 4), true, avx_os);
    add("AVX-512F", "Vector", cpuid_bit(7, 0, 'b', 16), true, avx512_os);
    add("AVX-512DQ", "Vector", cpuid_bit(7, 0, 'b', 17), true, avx512_os);
    add("AVX-512CD", "Vector", cpuid_bit(7, 0, 'b', 28), true, avx512_os);
    add("AVX-512BW", "Vector", cpuid_bit(7, 0, 'b', 30), true, avx512_os);
    add("AVX-512VL", "Vector", cpuid_bit(7, 0, 'b', 31), true, avx512_os);
    add("FMA3", "Vector", cpuid_bit(1, 0, 'c', 12), true, avx_os);
    add("AES-NI", "Cryptography", cpuid_bit(1, 0, 'c', 25));
    add("SHA", "Cryptography", cpuid_bit(7, 0, 'b', 29));
    add("BMI1", "Bit manipulation", cpuid_bit(7, 0, 'b', 3));
    add("BMI2", "Bit manipulation", cpuid_bit(7, 0, 'b', 8));
    add("POPCNT", "Bit manipulation", cpuid_bit(1, 0, 'c', 23));
    add("LZCNT", "Bit manipulation", cpuid_bit(0x80000001u, 0, 'c', 5));
    add("ADX", "Bit manipulation", cpuid_bit(7, 0, 'b', 19));
    add("RDRAND", "Random number", cpuid_bit(1, 0, 'c', 30));
    add("RDSEED", "Random number", cpuid_bit(7, 0, 'b', 18));
    add("AMX-TILE", "Matrix", cpuid_bit(7, 0, 'd', 24));
    add("AMX-INT8", "Matrix", cpuid_bit(7, 0, 'd', 25));
    add("AMX-BF16", "Matrix", cpuid_bit(7, 0, 'd', 22));
    add("VMX", "Virtualization", cpuid_bit(1, 0, 'c', 5));
    add("SVM", "Virtualization", cpuid_bit(0x80000001u, 0, 'c', 2));
    add("NX", "Security", cpuid_bit(0x80000001u, 0, 'd', 20));
    add("SMEP", "Security", cpuid_bit(7, 0, 'b', 7));
    add("SMAP", "Security", cpuid_bit(7, 0, 'b', 20));
    add("SGX", "Security", cpuid_bit(7, 0, 'b', 2));
    add("CET-SS", "Security", cpuid_bit(7, 0, 'c', 7));
    add("CET-IBT", "Security", cpuid_bit(7, 0, 'd', 20));
#else
    add("CPUID", "Architecture", false);
#endif
    return result;
}


std::string read_cpu_temperature() {
    double hottest = -1000.0;
    bool found = false;
    for (const auto& chip : list_directory("/sys/class/hwmon")) {
        std::string chip_name = read_file(chip / "name");
        std::transform(chip_name.begin(), chip_name.end(), chip_name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool cpu_chip = chip_name.find("coretemp") != std::string::npos ||
                              chip_name.find("k10temp") != std::string::npos ||
                              chip_name.find("cpu") != std::string::npos ||
                              chip_name.find("zenpower") != std::string::npos;
        for (const auto& sensor : list_directory(chip)) {
            const auto filename = sensor.filename().string();
            if (filename.rfind("temp", 0) != 0 || filename.find("_input") == std::string::npos)
                continue;
            const auto label_path = sensor.parent_path() /
                (filename.substr(0, filename.find("_input")) + "_label");
            std::string label = read_file(label_path);
            std::transform(label.begin(), label.end(), label.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool cpu_label = label.find("package") != std::string::npos ||
                                   label.find("tctl") != std::string::npos ||
                                   label.find("tdie") != std::string::npos ||
                                   label.find("cpu") != std::string::npos ||
                                   label.find("core 0") != std::string::npos;
            if (!cpu_chip && !cpu_label) continue;
            try {
                const double value = std::stod(read_file(sensor)) / 1000.0;
                if (value > -20.0 && value < 150.0) {
                    hottest = std::max(hottest, value);
                    found = true;
                }
            } catch (...) {}
        }
    }
    if (!found) {
        for (const auto& zone : list_directory("/sys/class/thermal")) {
            if (zone.filename().string().rfind("thermal_zone", 0) != 0) continue;
            std::string type = read_file(zone / "type");
            std::transform(type.begin(), type.end(), type.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (type.find("cpu") == std::string::npos &&
                type.find("pkg") == std::string::npos &&
                type.find("soc") == std::string::npos) continue;
            try {
                const double value = std::stod(read_file(zone / "temp")) / 1000.0;
                if (value > -20.0 && value < 150.0) {
                    hottest = std::max(hottest, value);
                    found = true;
                }
            } catch (...) {}
        }
    }
    if (!found) return "Not exposed";
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(1);
    out << hottest << " °C";
    return out.str();
}

void refresh_live_metrics(CpuInfo& cpu) {
    const auto frequency = human_khz(read_file(
        "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"));
    if (frequency != "Not exposed") cpu.current_frequency = frequency;
    cpu.current_temperature = read_cpu_temperature();
}

CpuInfo detect_cpu() {
    CpuInfo cpu;
    const auto fields = parse_cpuinfo();
    auto get = [&](const std::string& key) -> std::string {
        const auto it = fields.find(key);
        return it == fields.end() ? "N/A" : it->second;
    };

    cpu.model = get("model name");
    if (cpu.model == "N/A") cpu.model = get("Hardware");
    cpu.vendor = get("vendor_id");
    cpu.family = get("cpu family");
    cpu.model_id = get("model");
    cpu.stepping = get("stepping");
    cpu.microcode = get("microcode");
    cpu.flags = get("flags");
    if (cpu.flags == "N/A") cpu.flags = get("Features");
    cpu.architecture = "x86-64";
#if COREFVIEW_X86
    unsigned eax = 0, ebx = 0, ecx = 0, edx = 0;
    char vendor[13] = {};
    __get_cpuid(0, &eax, &ebx, &ecx, &edx);
    std::memcpy(vendor, &ebx, 4);
    std::memcpy(vendor + 4, &edx, 4);
    std::memcpy(vendor + 8, &ecx, 4);
    if (vendor[0] != '\0') cpu.vendor = vendor;
#endif

    const auto cpu_entries = list_directory("/sys/devices/system/cpu");
    std::set<std::string> core_ids;
    std::set<std::string> package_ids;
    for (const auto& entry : cpu_entries) {
        const auto name = entry.filename().string();
        if (name.rfind("cpu", 0) != 0 || name.size() <= 3 ||
            !std::all_of(name.begin() + 3, name.end(),
                         [](unsigned char c) { return std::isdigit(c); })) continue;
        if (read_file(entry / "online") == "0") continue;
        const int cpu_id = std::stoi(name.substr(3));
        cpu.logical_cpu_ids.push_back(cpu_id);
        ++cpu.logical_cpus;
        const auto topology = entry / "topology";
        const auto core = read_file(topology / "core_id");
        const auto package = read_file(topology / "physical_package_id");
        if (!core.empty() && !package.empty()) {
            core_ids.insert(package + ":" + core);
            package_ids.insert(package);
        }
    }
    std::sort(cpu.logical_cpu_ids.begin(), cpu.logical_cpu_ids.end());
    cpu.physical_cores = static_cast<int>(core_ids.size());
    cpu.sockets = static_cast<int>(package_ids.size());
    if (cpu.physical_cores == 0) cpu.physical_cores = cpu.logical_cpus;
    if (cpu.sockets == 0 && cpu.logical_cpus > 0) cpu.sockets = 1;

    const fs::path cpufreq = "/sys/devices/system/cpu/cpu0/cpufreq";
    cpu.max_frequency = human_khz(read_file(cpufreq / "cpuinfo_max_freq"));
    cpu.current_frequency = human_khz(read_file(cpufreq / "scaling_cur_freq"));
    cpu.governor = read_file(cpufreq / "scaling_governor");
    cpu.scaling_driver = read_file(cpufreq / "scaling_driver");

    for (const auto& entry : list_directory("/sys/devices/system/cpu/cpu0/cache")) {
        std::error_code error;
        if (!fs::is_directory(entry, error) || error) continue;
        const auto level = read_file(entry / "level");
        const auto type = read_file(entry / "type");
        const auto size = read_file(entry / "size");
        if (type == "Instruction") continue;
        if (level == "1" && !size.empty()) cpu.l1_cache = size;
        else if (level == "2" && !size.empty()) cpu.l2_cache = size;
        else if (level == "3" && !size.empty()) cpu.l3_cache = size;
        if (cpu.cache_line == "N/A") {
            const auto line = read_file(entry / "coherency_line_size");
            if (!line.empty()) cpu.cache_line = line + " bytes";
        }
    }
    cpu.features = detect_features();
    refresh_live_metrics(cpu);
    return cpu;
}

const CpuFeature* find_feature(const CpuInfo& cpu, std::string_view name) {
    const auto it = std::find_if(cpu.features.begin(), cpu.features.end(),
        [&](const CpuFeature& feature) { return feature.name == name; });
    return it == cpu.features.end() ? nullptr : &*it;
}

Color group_color(const std::string& group) {
    if (group == "Vector") return kCyan;
    if (group == "Cryptography") return kGreen;
    if (group == "Bit manipulation") return kPurple;
    if (group == "Random number") return kOrange;
    if (group == "Matrix") return kBlue;
    if (group == "Security") return kGreen;
    if (group == "Virtualization") return kOrange;
    return kMuted;
}

std::string feature_inventory(const CpuInfo& cpu) {
    std::ostringstream output;
    const std::vector<std::string> groups = {
        "Vector", "Cryptography", "Bit manipulation", "Random number",
        "Matrix", "Virtualization", "Security"
    };
    for (const auto& group : groups) {
        output << group << '\n';
        for (const auto& feature : cpu.features) {
            if (feature.group != group) continue;
            output << "  " << (feature.supported ? "Supported" : "Not reported")
                   << "  |  " << feature.name;
            if (feature.supported && feature.os_state_relevant)
                output << "  |  OS state: " << (feature.os_enabled ? "enabled" : "not enabled");
            output << '\n';
        }
        output << '\n';
    }
    output << "CPUID support is reported separately from operating-system state.\n";
    output << "AVX-family usability requires the relevant XCR0 state to be enabled.\n";
    return output.str();
}

std::string power_details(const CpuInfo& cpu) {
    std::ostringstream output;
    output << "FREQUENCY\n";
    output << "Maximum frequency: " << cpu.max_frequency << '\n';
    output << "Current frequency (CPU 0): " << cpu.current_frequency << '\n';
    output << "CPU temperature: " << cpu.current_temperature << '\n';
    output << "Scaling governor: " << (cpu.governor.empty() ? "Not exposed" : cpu.governor) << '\n';
    output << "Scaling driver: " << (cpu.scaling_driver.empty() ? "Not exposed" : cpu.scaling_driver) << "\n\n";
    output << "PER-CPU FREQUENCY\n";
    for (const int cpu_id : cpu.logical_cpu_ids) {
        const auto value = read_file("/sys/devices/system/cpu/cpu" +
                                     std::to_string(cpu_id) + "/cpufreq/scaling_cur_freq");
        output << "CPU " << cpu_id << ": " << human_khz(value) << '\n';
    }
    output << "\nPOWER CONTROLS\n";
    const std::vector<std::pair<std::string, fs::path>> controls = {
        {"Intel P-state", "/sys/devices/system/cpu/intel_pstate/status"},
        {"Intel P-state turbo control", "/sys/devices/system/cpu/intel_pstate/no_turbo"},
        {"CPU boost", "/sys/devices/system/cpu/cpufreq/boost"},
        {"Energy preference", "/sys/devices/system/cpu/cpu0/cpufreq/energy_performance_preference"},
        {"Available energy preferences", "/sys/devices/system/cpu/cpu0/cpufreq/energy_performance_available_preferences"}
    };
    for (const auto& [label, path] : controls) {
        const auto value = read_file(path);
        output << label << ": " << (value.empty() ? "Not exposed" : value) << '\n';
    }
    output << "\nFrequency readings are kernel-reported snapshots, not guaranteed clock limits.\n";
    return output.str();
}

std::string security_details(const CpuInfo& cpu) {
    std::ostringstream output;
    const auto flags = parse_flags(cpu.flags);
    output << "CPU SECURITY FEATURES\n";
    const std::vector<std::pair<std::string, std::string>> items = {
        {"NX / XD", "nx"}, {"SMEP", "smep"}, {"SMAP", "smap"},
        {"CET shadow stack", "user_shstk"}, {"CET indirect branch tracking", "ibt"},
        {"Intel SGX", "sgx"}, {"Intel TXT", "smx"},
        {"Speculation control", "ibrs"}, {"IBPB", "ibpb"},
        {"STIBP", "stibp"}, {"SSBD", "ssbd"}, {"MD_CLEAR", "md_clear"}
    };
    for (const auto& [name, flag] : items)
        output << name << ": " << (flags.contains(flag) ? "Kernel CPU flag present" : "Not reported in /proc/cpuinfo") << '\n';

    output << "\nKERNEL VULNERABILITY STATUS\n";
    const fs::path vulnerability_path = "/sys/devices/system/cpu/vulnerabilities";
    const auto entries = list_directory(vulnerability_path);
    if (entries.empty()) {
        output << "Vulnerability status interface is not available.\n";
    } else {
        for (const auto& entry : entries) {
            const auto value = read_file(entry);
            output << entry.filename().string() << ": " << (value.empty() ? "Unavailable" : value) << '\n';
        }
    }
    output << "\nMitigation descriptions are provided by the running kernel.\n";
    return output.str();
}

std::string topology_details(const CpuInfo& cpu) {
    std::ostringstream output;
    output << "SYSTEM TOPOLOGY\n";
    output << "Logical CPUs: " << cpu.logical_cpus << '\n';
    output << "Physical cores: " << cpu.physical_cores << '\n';
    output << "Packages / sockets: " << cpu.sockets << '\n';
    output << "\nCACHE HIERARCHY\n";
    output << "L1 data cache: " << cpu.l1_cache << '\n';
    output << "L2 cache: " << cpu.l2_cache << '\n';
    output << "L3 cache: " << cpu.l3_cache << '\n';
    output << "Cache line size: " << cpu.cache_line << "\n\n";
    output << "LOGICAL CPU MAP\n";
    for (const int cpu_id : cpu.logical_cpu_ids) {
        const fs::path base = "/sys/devices/system/cpu/cpu" + std::to_string(cpu_id) + "/topology";
        const auto package = read_file(base / "physical_package_id");
        const auto core = read_file(base / "core_id");
        const auto siblings = read_file(base / "thread_siblings_list");
        output << "CPU " << cpu_id << "  |  package " << (package.empty() ? "N/A" : package)
               << "  |  core " << (core.empty() ? "N/A" : core)
               << "  |  siblings " << (siblings.empty() ? "N/A" : siblings) << '\n';
    }
    int numa_nodes = 0;
    for (const auto& entry : list_directory("/sys/devices/system/node"))
        if (entry.filename().string().rfind("node", 0) == 0) ++numa_nodes;
    output << "\nNUMA nodes: " << (numa_nodes ? std::to_string(numa_nodes) : "Not exposed") << '\n';
    return output.str();
}

std::string thermal_details() {
    std::ostringstream output;
    output << "THERMAL ZONES\n";
    bool found = false;
    for (const auto& entry : list_directory("/sys/class/thermal")) {
        const auto name = entry.filename().string();
        if (name.rfind("thermal_zone", 0) != 0) continue;
        found = true;
        const auto type = read_file(entry / "type");
        const auto temp = read_file(entry / "temp");
        output << (type.empty() ? name : type) << ": ";
        if (!temp.empty()) {
            try { output << (std::stod(temp) / 1000.0) << " °C"; }
            catch (...) { output << temp; }
        } else output << "Temperature unavailable";
        const auto trip = read_file(entry / "trip_point_0_temp");
        if (!trip.empty()) {
            try { output << "  |  trip point " << (std::stod(trip) / 1000.0) << " °C"; }
            catch (...) {}
        }
        output << '\n';
    }
    if (!found) output << "No thermal zones are exposed through /sys/class/thermal.\n";

    output << "\nHARDWARE MONITOR SENSORS\n";
    found = false;
    for (const auto& chip : list_directory("/sys/class/hwmon")) {
        const auto chip_name = read_file(chip / "name");
        for (const auto& sensor : list_directory(chip)) {
            const auto filename = sensor.filename().string();
            if (filename.rfind("temp", 0) != 0 || filename.find("_input") == std::string::npos) continue;
            found = true;
            const auto value = read_file(sensor);
            output << (chip_name.empty() ? chip.filename().string() : chip_name)
                   << " / " << filename << ": ";
            try { output << (std::stod(value) / 1000.0) << " °C"; }
            catch (...) { output << (value.empty() ? "Unavailable" : value); }
            const auto label = read_file(sensor.parent_path() /
                (filename.substr(0, filename.find("_input")) + "_label"));
            if (!label.empty()) output << " (" << label << ")";
            output << '\n';
        }
    }
    if (!found) output << "No hwmon temperature inputs found.\n";
    output << "\nSensor availability depends on firmware, kernel drivers and permissions.\n";
    return output.str();
}

std::string other_details(const CpuInfo& cpu) {
    std::ostringstream output;
    const auto flags = parse_flags(cpu.flags);
    auto flag = [&](const std::string& name) { return flags.contains(name) ? "Flag present" : "Not reported"; };
    output << "PROCESSOR IDENTIFICATION\n";
    output << "Vendor: " << cpu.vendor << '\n';
    output << "CPU family: " << cpu.family << '\n';
    output << "Model: " << cpu.model_id << '\n';
    output << "Stepping: " << cpu.stepping << '\n';
    output << "Microcode revision: " << cpu.microcode << "\n\n";
    output << "VIRTUALIZATION AND SYSTEM CAPABILITIES\n";
    output << "Intel VT-x / AMD-V: " << ((flags.contains("vmx") || flags.contains("svm")) ? "Flag present" : "Not reported") << '\n';
    output << "Extended Page Tables (EPT): " << flag("ept") << '\n';
    output << "IOMMU hint: " << flag("intel_iommu") << '\n';
    output << "RDRAND: " << flag("rdrand") << '\n';
    output << "RDSEED: " << flag("rdseed") << '\n';
    output << "Hardware performance counters: " << flag("arch_perfmon") << '\n';
#if COREFVIEW_X86
    output << "\nCPUID LIMITS\n";
    output << "Maximum basic leaf: " << __get_cpuid_max(0, nullptr) << '\n';
    output << "Maximum extended leaf: " << __get_cpuid_max(0x80000000u, nullptr) << '\n';
#endif
    output << "\nRAW KERNEL CPU FLAGS\n" << cpu.flags << '\n';
    return output.str();
}

Element stat_card(const std::string& value, const std::string& label, Color accent) {
    return vbox({
        text(value) | bold | color(accent) | center,
        text(label) | color(kMuted) | center
    }) | borderStyled(ROUNDED, kBorder) | bgcolor(kSurface) | flex;
}

Element stat_chip(const std::string& value, const std::string& label, Color accent) {
    return text(" " + value + " " + label + " ") | bold | color(accent)
        | borderStyled(ROUNDED, kBorder) | bgcolor(kSurface);
}

Element capability_badge(const CpuFeature& feature) {
    const bool usable = feature.supported && (!feature.os_state_relevant || feature.os_enabled);
    const Color accent = usable ? group_color(feature.group) : kOrange;
    const std::string suffix = feature.os_state_relevant && !feature.os_enabled ? " !" : "";
    return hbox({
        text(" " + feature.name + suffix + " ") | bold | color(feature.supported ? accent : kMuted)
    }) | borderStyled(ROUNDED, feature.supported ? accent : kBorder)
      | bgcolor(kSurface);
}

std::vector<std::string> wrap_lines(const std::string& content, int width) {
    width = std::max(16, width);
    std::vector<std::string> result;
    std::istringstream input(content);
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) {
            result.emplace_back();
            continue;
        }
        const std::string indent = (line.size() > 0 && line[0] == ' ') ? "  " : "";
        std::istringstream words(line);
        std::string word;
        std::string current;
        while (words >> word) {
            if (current.empty()) {
                current = indent + word;
            } else if (static_cast<int>(current.size() + word.size() + 1) <= width) {
                current += " " + word;
            } else {
                result.push_back(current);
                current = indent + word;
            }
            // Preserve a very long unbroken token without dropping characters.
            while (static_cast<int>(current.size()) > width) {
                result.push_back(current.substr(0, static_cast<std::size_t>(width)));
                current.erase(0, static_cast<std::size_t>(width));
            }
        }
        if (!current.empty()) result.push_back(current);
    }
    return result;
}

std::string detail_text(const CpuInfo& cpu, int page) {
    switch (page) {
        case 0: return feature_inventory(cpu);
        case 1: return power_details(cpu);
        case 2: return security_details(cpu);
        case 3: return topology_details(cpu);
        case 4: return thermal_details();
        case 5: return other_details(cpu);
        default: return {};
    }
}

// Ask xterm-compatible terminal emulators for a comfortable initial size when
// the current window is too small. Unsupported emulators simply ignore this;
// the responsive layout remains the fallback.
void request_comfortable_terminal_size() {
    if (!::isatty(STDOUT_FILENO)) return;
    winsize size{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != 0) return;
    if (size.ws_col >= 100 && size.ws_row >= 30) return;

    const char* term = std::getenv("TERM");
    if (!term || std::string_view(term) == "dumb") return;

    // Xterm window-op: resize to 100 columns x 30 rows. Terminals may decline it.
    std::cout << "\x1b[8;30;100t" << std::flush;
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
}

Element detail_line(const std::string& line) {
    if (line.empty()) return text(" ");
    const bool heading = line.find("\n") == std::string::npos &&
        line.size() < 42 && line.find(':') == std::string::npos &&
        line.find("  |  ") == std::string::npos &&
        (line == "Vector" || line == "Cryptography" || line == "Bit manipulation" ||
         line == "Random number" || line == "Matrix" || line == "Virtualization" ||
         line == "Security" || line.find("FREQUENCY") != std::string::npos ||
         line.find("TOPOLOGY") != std::string::npos || line.find("CACHE") != std::string::npos ||
         line.find("SENSORS") != std::string::npos || line.find("PROCESSOR") != std::string::npos ||
         line.find("CAPABILITIES") != std::string::npos || line.find("IDENTIFICATION") != std::string::npos ||
         line.find("CPU MAP") != std::string::npos || line.find("VULNERABILITY") != std::string::npos ||
         line.find("CONTROLS") != std::string::npos || line.find("LIMITS") != std::string::npos);
    if (heading) return text(line) | bold | color(kCyan);
    if (line.find("Not reported") != std::string::npos || line.find("Not exposed") != std::string::npos ||
        line.find("Unavailable") != std::string::npos)
        return text(line) | color(kMuted);
    if (line.find("not enabled") != std::string::npos)
        return text(line) | color(kOrange);
    if (line.find("Supported") != std::string::npos || line.find("enabled") != std::string::npos ||
        line.find("Flag present") != std::string::npos)
        return text(line) | color(kGreen);
    return text(line) | color(kText);
}

} // namespace

int main() {
    request_comfortable_terminal_size();
    CpuInfo cpu = detect_cpu();
    int active_page = -1;
    int scroll_offset = 0;
    int visible_rows = 8;
    int nav_columns_state = 3;
    int focused_button_index = 0;
    bool navigation_interacted = false;
    std::atomic<bool> live_refresh_enabled{true};

    ScreenInteractive screen = ScreenInteractive::Fullscreen();

    std::vector<Component> buttons;
    for (int index = 0; index < static_cast<int>(kPages.size()); ++index) {
        ButtonOption option = ButtonOption::Simple();
        const Color accent = kPageColors[static_cast<std::size_t>(index)];
        option.transform = [&, index, accent](EntryState state) {
            const int width_now = Terminal::Size().dimx;
            std::string label = state.label;
            if (width_now < 60) {
                const std::array<std::string, 6> compact_labels = {
                    "ISA", "Power", "Security", "Topology", "Thermals", "Other"
                };
                label = compact_labels[static_cast<std::size_t>(index)];
            }
            const bool selected = active_page == index;
            const bool highlighted = state.focused && navigation_interacted;
            const Color background = highlighted ? accent : (selected ? Color::RGB(36, 53, 72) : kSurface);
            const Color foreground = highlighted ? kBackground : (selected ? accent : kText);
            const Color outline = highlighted || selected ? accent : kBorder;
            return hbox({
                text(" "),
                text(label) | bold | color(foreground),
                text(" ")
            }) | bgcolor(background) | borderStyled(ROUNDED, outline);
        };
        buttons.push_back(Button(kPages[static_cast<std::size_t>(index)], [&, index] {
            navigation_interacted = true;
            live_refresh_enabled.store(false);
            active_page = index;
            focused_button_index = index;
            scroll_offset = 0;
        }, option));
    }

    ButtonOption overview_option = ButtonOption::Simple();
    overview_option.transform = [](EntryState state) {
        return text("  Overview / Summary  ") | bold
            | color(state.focused ? kBackground : kCyan)
            | bgcolor(state.focused ? kCyan : kSurface)
            | borderStyled(ROUNDED, kCyan);
    };
    auto overview_button = Button("Overview / Summary", [&] {
        navigation_interacted = true;
        live_refresh_enabled.store(true);
        active_page = -1;
        scroll_offset = 0;
    }, overview_option);
    std::vector<Component> all_navigation_components = buttons;
    all_navigation_components.push_back(overview_button);
    auto nav_container = Container::Vertical(all_navigation_components);
    auto app = Renderer(nav_container, [&] {
        const auto dimensions = Terminal::Size();
        const int terminal_width = std::max(20, dimensions.dimx);
        const int terminal_height = std::max(12, dimensions.dimy);
        const bool compact = terminal_height < 27;
        const bool very_compact = terminal_height < 18;
        const int max_width = std::min(112, std::max(20, terminal_width - 2));
        const int nav_columns = terminal_width >= 100 ? 3 : (terminal_width >= 30 ? 2 : 1);
        nav_columns_state = nav_columns;

        // Build a responsive navigation grid from the real Button components.
        Elements nav_rows;
        for (int start = 0; start < static_cast<int>(buttons.size()); start += nav_columns) {
            Elements row;
            for (int column = 0; column < nav_columns && start + column < static_cast<int>(buttons.size()); ++column) {
                row.push_back(buttons[static_cast<std::size_t>(start + column)]->Render() | flex);
                if (column + 1 < nav_columns && start + column + 1 < static_cast<int>(buttons.size()))
                    row.push_back(text("  "));
            }
            if (row.size() < static_cast<std::size_t>(nav_columns * 2 - 1)) row.push_back(filler());
            nav_rows.push_back(hbox(std::move(row)));
        }
        Element navigation = vbox(std::move(nav_rows));

        Element main_content;
        if (active_page < 0) {
            const std::string model = cpu.model.empty() ? "Unknown CPU" : cpu.model;
            const std::string metadata = cpu.vendor + "   /   " + cpu.architecture +
                "   /   Family " + cpu.family + " Model " + cpu.model_id;

            Element identity;
            if (very_compact) {
                identity = vbox({
                    text(model) | bold | color(kText),
                    hbox({
                        text("Now ") | color(kMuted),
                        text(cpu.current_frequency) | bold | color(kPurple),
                        text("  Max ") | color(kMuted),
                        text(cpu.max_frequency) | bold | color(kPurple),
                        filler(),
                        text(cpu.current_temperature) | color(kOrange)
                    })
                }) | borderStyled(ROUNDED, kCyan) | bgcolor(kSurface);
            } else {
                identity = vbox({
                    text(model) | bold | color(kText),
                    paragraph(metadata) | color(kMuted),
                    hbox({
                        text("Current  ") | color(kMuted),
                        text(cpu.current_frequency) | bold | color(kPurple),
                        text("     Maximum  ") | color(kMuted),
                        text(cpu.max_frequency) | bold | color(kPurple),
                        filler(),
                        text("Microcode  ") | color(kMuted),
                        text(cpu.microcode) | color(kText)
                    }),
                    hbox({
                        text("CPU temperature  ") | color(kMuted),
                        text(cpu.current_temperature) | bold |
                            color(cpu.current_temperature == "Not exposed" ? kMuted : kOrange),
                        filler()
                    })
                }) | borderStyled(ROUNDED, kCyan) | bgcolor(kSurface)
                  | size(WIDTH, LESS_THAN, max_width - 4);
            }

            Elements stats;
            stats.push_back(stat_card(std::to_string(cpu.physical_cores), "PHYSICAL CORES", kCyan));
            stats.push_back(stat_card(std::to_string(cpu.logical_cpus), "LOGICAL THREADS", kPurple));
            stats.push_back(stat_card(cpu.current_frequency, "CURRENT FREQUENCY", kGreen));
            stats.push_back(stat_card(cpu.current_temperature, "CPU TEMPERATURE", kOrange));

            Element stat_row;
            if (very_compact) {
                stat_row = hflow({
                    stat_chip(std::to_string(cpu.physical_cores), "cores", kCyan),
                    stat_chip(std::to_string(cpu.logical_cpus), "threads", kPurple),
                    stat_chip(cpu.current_frequency, "now", kGreen),
                    stat_chip(cpu.current_temperature, "temp", kOrange)
                });
            } else if (terminal_width >= 100 && !compact) {
                stat_row = hbox({
                    stats[0] | flex, text(" "),
                    stats[1] | flex, text(" "),
                    stats[2] | flex, text(" "),
                    stats[3] | flex
                });
            } else if (terminal_width >= 48) {
                stat_row = vbox({
                    hbox({stats[0] | flex, text(" "), stats[1] | flex}),
                    hbox({stats[2] | flex, text(" "), stats[3] | flex})
                });
            } else {
                stat_row = vbox({stats[0], stats[1], stats[2], stats[3]});
            }

            Elements badges;
            const std::array<std::string, 10> prominent = {
                "AVX2", "AVX", "AES-NI", "FMA3", "SSE4.2",
                "BMI2", "SHA", "VMX", "SVM", "POPCNT"
            };
            for (const auto& name : prominent) {
                const auto* feature = find_feature(cpu, name);
                if (feature && feature->supported)
                    badges.push_back(capability_badge(*feature));
                if (very_compact && badges.size() >= 5) break;
            }
            if (badges.empty())
                badges.push_back(text("No prominent instruction-set flags detected") | color(kMuted));

            Element capability_row = hflow(std::move(badges));
            Element quick_metadata = text(
                "Family " + cpu.family + "  /  Model " + cpu.model_id +
                "  /  Stepping " + cpu.stepping + "  /  L3 " + cpu.l3_cache
            ) | color(kMuted);

            const bool show_home_navigation = terminal_height >= 18;
            Element home_navigation = show_home_navigation
                ? navigation
                : text("Press 1-6 to open a section  |  q to quit") | color(kMuted) | center;

            if (very_compact) {
                main_content = vbox({identity, stat_row, capability_row, home_navigation});
            } else if (compact) {
                main_content = vbox({identity, stat_row, capability_row, quick_metadata, home_navigation});
            } else {
                main_content = vbox({
                    identity,
                    stat_row,
                    hbox({
                        text("KEY CPU FEATURES") | bold | color(kMuted),
                        filler(),
                        text("Full inventory in Advanced ISA") | color(kMuted)
                    }),
                    capability_row,
                    quick_metadata,
                    text(""),
                    home_navigation
                });
            }
        } else {
            const Color accent = kPageColors[static_cast<std::size_t>(active_page)];
            const std::string title = kPages[static_cast<std::size_t>(active_page)];
            const int content_width = std::max(30, max_width - 10);
            const auto lines = wrap_lines(detail_text(cpu, active_page), content_width);
            const int possible_nav_rows =
                (static_cast<int>(buttons.size()) + nav_columns - 1) / nav_columns;
            const bool show_detail_navigation =
                terminal_height >= possible_nav_rows * 3 + 13;
            const int nav_rows_count = show_detail_navigation ? possible_nav_rows : 0;
            // Reserve space for the overview control, page title, panel border,
            // and scroll hint. Never force the detail content beyond the viewport.
            visible_rows = std::max(1, terminal_height - nav_rows_count * 3 - 9);
            const int max_scroll = std::max(0, static_cast<int>(lines.size()) - visible_rows);
            scroll_offset = std::clamp(scroll_offset, 0, max_scroll);

            Elements visible;
            for (int row = scroll_offset; row < static_cast<int>(lines.size()) &&
                 row < scroll_offset + visible_rows; ++row) {
                visible.push_back(detail_line(lines[static_cast<std::size_t>(row)]));
            }
            if (visible.empty()) visible.push_back(text("No information exposed by this system.") | color(kMuted));

            Element detail_panel = vbox(std::move(visible))
                | borderStyled(ROUNDED, accent) | bgcolor(kSurface)
                | size(WIDTH, LESS_THAN, max_width - 4);
            const std::string scroll_status = lines.empty() ? "" :
                ("Rows " + std::to_string(scroll_offset + 1) + "-" +
                 std::to_string(std::min(scroll_offset + visible_rows, static_cast<int>(lines.size()))) +
                 " of " + std::to_string(lines.size()));
            Elements detail_elements = {
                hbox({overview_button->Render(), filler(), text(scroll_status) | color(kMuted)}),
                hbox({text(title) | bold | color(accent), filler(), text("Esc / Home: summary") | color(kMuted)}),
                detail_panel
            };
            if (show_detail_navigation) {
                detail_elements.push_back(navigation);
            } else {
                detail_elements.push_back(
                    text("1-6: switch section  |  Esc: summary") | color(kMuted) | center);
            }
            detail_elements.push_back(
                text("Page Up / Page Down or mouse wheel to scroll") | dim | center);
            main_content = vbox(std::move(detail_elements));
        }

        Element centered = vbox({
            main_content
        }) | size(WIDTH, LESS_THAN, max_width) | center;

        // Keep a visual margin on all sides without forcing fixed terminal sizes.
        return vbox({filler(), centered, filler()})
            | size(WIDTH, EQUAL, terminal_width)
            | size(HEIGHT, EQUAL, terminal_height)
            | bgcolor(kBackground);
    });

    auto interactive = CatchEvent(app, [&](Event event) {
        if (event == Event::Custom) {
            // Live polling is paused on detail pages so long feature inventories
            // remain stable and easy to select/copy in the terminal.
            if (active_page < 0) refresh_live_metrics(cpu);
            return true;
        }
        if (event.is_mouse()) navigation_interacted = true;
        if (event == Event::Character('q') || event == Event::Character('Q')) {
            screen.Exit();
            return true;
        }
        if (event == Event::Escape || event == Event::Home ||
            event == Event::Character('h') || event == Event::Character('H') ||
            event == Event::Character('0')) {
            active_page = -1;
            live_refresh_enabled.store(true);
            scroll_offset = 0;
            return true;
        }
        if (event == Event::ArrowLeft || event == Event::ArrowRight ||
            event == Event::ArrowUp || event == Event::ArrowDown) {
            navigation_interacted = true;
            const int count = static_cast<int>(buttons.size());
            int next = focused_button_index;
            if (event == Event::ArrowLeft) next = std::max(0, next - 1);
            if (event == Event::ArrowRight) next = std::min(count - 1, next + 1);
            if (event == Event::ArrowUp) next = std::max(0, next - std::max(1, nav_columns_state));
            if (event == Event::ArrowDown) next = std::min(count - 1, next + std::max(1, nav_columns_state));
            focused_button_index = next;
            buttons[static_cast<std::size_t>(focused_button_index)]->TakeFocus();
            return true;
        }
        if (event == Event::Character('r') || event == Event::Character('R')) {
            cpu = detect_cpu();
            scroll_offset = 0;
            return true;
        }
        for (int index = 0; index < 6; ++index) {
            if (event == Event::Character(static_cast<char>('1' + index))) {
                navigation_interacted = true;
                live_refresh_enabled.store(false);
                active_page = index;
                focused_button_index = index;
                buttons[static_cast<std::size_t>(index)]->TakeFocus();
                scroll_offset = 0;
                return true;
            }
        }
        if (active_page >= 0) {
            if (event == Event::PageDown || event == Event::Character(' ')) {
                scroll_offset += std::max(3, visible_rows - 2);
                return true;
            }
            if (event == Event::PageUp) {
                scroll_offset = std::max(0, scroll_offset - std::max(3, visible_rows - 2));
                return true;
            }
            if (event == Event::Home) {
                scroll_offset = 0;
                return true;
            }
            if (event == Event::End) {
                scroll_offset = 1000000;
                return true;
            }
            if (event.is_mouse() && event.mouse().button == Mouse::WheelDown) {
                scroll_offset += 3;
                return true;
            }
            if (event.is_mouse() && event.mouse().button == Mouse::WheelUp) {
                scroll_offset = std::max(0, scroll_offset - 3);
                return true;
            }
        }
        return false;
    });

    screen.TrackMouse(true);

    std::atomic<bool> stop_refresh{false};
    std::thread refresh_thread([&] {
        while (!stop_refresh.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (!stop_refresh.load() && live_refresh_enabled.load())
                screen.PostEvent(Event::Custom);
        }
    });

    screen.Loop(interactive);
    stop_refresh.store(true);
    if (refresh_thread.joinable()) refresh_thread.join();
    return 0;
}
