#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Day = int;
using Row = std::vector<std::string>;

std::string safe(std::string_view s) {
    std::string result = "\"";
    constexpr char hex[] = "0123456789abcdef";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            result += '\\'; result += static_cast<char>(c);
        } else if (c < 32 || c == 127) {
            result += "\\u00"; result += hex[c/16]; result += hex[c%16];
        } else result += static_cast<char>(c);
    }
    return result + '"';
}

class CSV {
    std::istream &input;
    size_t line = 1;
public:
    size_t record_line = 1;
    explicit CSV(std::istream &source) : input(source) {}
    bool read(Row &record) {
        record.clear();
        record_line = line;
        enum { fresh, plain, quoted, closed } state = fresh;
        bool read_byte = false;
        std::string field;
        while (true) {
            int c = input.get();
            if (c < 0 && input.bad()) throw std::runtime_error("read failure");
            if (c < 0 && !read_byte) return false;
            read_byte = true;
            if (c == '\r' && input.peek() == '\n') { input.get(); c = '\n'; }
            if (c == '\n') ++line;
            if (state == quoted) {
                if (c < 0) throw std::runtime_error("unfinished quoted field");
                if (c == '"') state = closed;
                else field += static_cast<char>(c);
            } else if (state == closed && c == '"') {
                field += '"';
                state = quoted;
            } else if (c == ',' || c == '\n' || c < 0) {
                record.push_back(std::move(field));
                field.clear();
                if (c != ',') return true;
                state = fresh;
            } else if (state == fresh && c == '"') state = quoted;
            else {
                if (state == closed || c == '"' || c == '\r')
                    throw std::runtime_error("malformed CSV quoting");
                field += static_cast<char>(c);
                state = plain;
            }
            if (field.size() > 4096 || record.size() > 6)
                throw std::runtime_error("CSV record exceeds size limit");
        }
    }
};

template<class Fn>
void records(std::istream &input, const std::string &name, const Row &header, Fn action) {
    CSV csv(input);
    Row row;
    try {
        if (input.peek() == 0xef) {
            char bom[3]{};
            input.read(bom,3);
            if (std::string_view(bom,3) != "\xef\xbb\xbf")
                throw std::runtime_error("invalid UTF-8 BOM");
        }
        if (!csv.read(row) || row != header)
            throw std::runtime_error("incorrect header; see README");
        for (size_t n = 0; csv.read(row); ++n) {
            if (n == 100000) throw std::runtime_error("over 100000 input records");
            if (row.size() != header.size()) throw std::runtime_error("incorrect column count");
            action(row);
        }
    } catch (const std::exception &e) {
        throw std::runtime_error(name + " line " + std::to_string(csv.record_line) + ": " + e.what());
    }
}
bool leap(int y) { return y%4 == 0 && (y%100 != 0 || y%400 == 0); }
int before_year(int y) {
    --y;
    return y*365+y/4-y/100+y/400;
}
int month_length(int y, int m) {
    constexpr int lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return lengths[m-1]+(m == 2 && leap(y));
}
Day parse_day(std::string_view s) {
    if (s.size() == 10 && s[4] == '-' && s[7] == '-') {
        auto digits = [s](size_t off,size_t count) {
            int result = 0;
            for (size_t i=off;i<off+count;++i) {
                if (s[i] < '0' || s[i] > '9') return -1;
                result = result*10+s[i]-'0';
            }
            return result;
        };
        int y = digits(0,4), m = digits(5,2), d = digits(8,2);
        if (y >= 1 && m >= 1 && m <= 12 && d >= 1 && d <= month_length(y,m)) {
            for (int i=1;i<m;++i) d += month_length(y,i);
            return before_year(y)+d;
        }
    }
    throw std::runtime_error("expected a valid YYYY-MM-DD date");
}
std::string format(Day d) {
    int lo = 1, hi = 10000;
    while (hi-lo>1) {
        int mid = (hi+lo)/2;
        if (before_year(mid)<d) lo=mid; else hi=mid;
    }
    d -= before_year(lo);
    int m = 1;
    while (d > month_length(lo,m)) d -= month_length(lo,m++);
    std::ostringstream s;
    s << std::setfill('0') << std::setw(4) << lo << '-' << std::setw(2) << m << '-' << std::setw(2) << d;
    return s.str();
}
std::string required(const std::string &s, const char *label) {
    if (s.find_first_not_of(" \t\r\n") == std::string::npos)
        throw std::runtime_error(std::string(label)+" is required");
    return s;
}
int interval(std::string_view s) {
    int value = 0;
    auto r = std::from_chars(s.data(),s.data()+s.size(),value);
    if (r.ec != std::errc{} || r.ptr != s.data()+s.size() || value <= 0 || value > 36500)
        throw std::runtime_error("interval_days must be between 1 and 36500");
    return value;
}

struct Event { Day day; Day expires; bool pass; std::string certificate; };
struct Run { std::string id,serial; Day start,end; };
struct Exception { Day start,end; std::string approval; };
struct Instrument { std::vector<Event> events; std::vector<Exception> exceptions; };
using Registry = std::map<std::string,Instrument>;

void calibration(std::istream &input, Registry &instruments) {
    std::set<std::string> ids;
    records(input,"calibrations",{"serial","calibrated_on","result","interval_days","certificate"},[&](const Row &r){
        auto serial = required(r[0],"serial");
        auto cert = required(r[4],"certificate");
        auto day = parse_day(r[1]);
        if (!ids.insert(cert).second) throw std::runtime_error("duplicate certificate ID");
        if (r[2] == "pass") instruments[serial].events.push_back({day,day+interval(r[3]),true,cert});
        else if (r[2] == "fail" && r[3].empty()) instruments[serial].events.push_back({day,day,false,cert});
        else throw std::runtime_error("result must be pass or fail; fail requires blank interval_days");
    });
    for (auto &[serial,instrument] : instruments) {
        auto &events = instrument.events;
        std::sort(events.begin(),events.end(),[](auto &a,auto &b){return a.day < b.day;});
        for (size_t i=1;i<events.size();++i)
            if (events[i].day == events[i-1].day)
                throw std::runtime_error("ambiguous same-day calibration events for serial "+safe(serial));
    }
}
void exceptions(std::istream &input, Registry &instruments) {
    records(input,"exceptions",{"serial","valid_from","valid_through","approval_ref"},[&](const Row &r) {
        const auto serial = required(r[0],"serial");
        auto start = parse_day(r[1]), end = parse_day(r[2])+1;
        if (end <= start) throw std::runtime_error("reversed exception window");
        instruments[serial].exceptions.push_back({start,end,required(r[3],"approval_ref")});
    });
    for (auto &[serial,instrument] : instruments) {
        auto &windows = instrument.exceptions;
        std::sort(windows.begin(),windows.end(),[](auto &a,auto &b){return a.start < b.start;});
        for (size_t i=1;i<windows.size();++i)
            if (windows[i-1].end > windows[i].start)
                throw std::runtime_error("overlapping exception windows for serial "+safe(serial));
    }
}
std::vector<Run> measurements(std::istream &input) {
    std::set<std::string> ids;
    std::vector<Run> runs;
    records(input,"runs",{"run_id","serial","started_on","ended_on"},[&](const Row &r) {
        const auto id = required(r[0],"run_id"), serial = required(r[1],"serial");
        auto start = parse_day(r[2]), end = parse_day(r[3])+1;
        if (end <= start) throw std::runtime_error("run ends before it starts");
        if (!ids.insert(id).second) throw std::runtime_error("duplicate run ID");
        runs.push_back({id,serial,start,end});
    });
    std::sort(runs.begin(),runs.end(),[](auto &a,auto &b){return a.id < b.id;});
    return runs;
}

struct Segment {
    Day start,end;
    std::string state,basis,certificate,approval;
};
std::vector<Segment> audit(const Run &r, const Instrument &instrument) {
    const auto &events = instrument.events;
    const auto &windows = instrument.exceptions;
    auto after_event = std::upper_bound(events.begin(),events.end(),r.start,
        [](Day d,const Event &e){return d < e.day;});
    auto active_window = std::upper_bound(windows.begin(),windows.end(),r.start,
        [](Day d,const Exception &e){return d < e.end;});
    std::vector<Segment> spans;
    for (Day cursor = r.start;cursor < r.end;) {
        Day next = r.end;
        if (after_event != events.end()) next = std::min(next,after_event->day);
        bool approved = false;
        std::string approval, certificate, state="uncovered", basis="no_prior_calibration";
        if (after_event != events.begin()) {
            const auto &event = *std::prev(after_event);
            certificate = event.certificate;
            if (!event.pass) basis = "failed_calibration";
            else if (cursor < event.expires) {
                next = std::min(next,event.expires);
                state = "calibrated"; basis = "valid_certificate";
            } else basis = "expired_calibration";
        }
        if (active_window != windows.end()) {
            if (cursor < active_window->start) next = std::min(next,active_window->start);
            else {
                next = std::min(next,active_window->end);
                approved = true;
                approval = active_window->approval;
            }
        }
        if (approved && state == "uncovered") state = "exception";
        else approval.clear();
        if (!spans.empty() && spans.back().state == state && spans.back().basis == basis &&
            spans.back().certificate == certificate && spans.back().approval == approval) {
            spans.back().end = next;
        } else spans.push_back({cursor,next,state,basis,certificate,approval});
        cursor = next;
        if (active_window != windows.end() && active_window->end == cursor) ++active_window;
        if (after_event != events.end() && after_event->day == cursor) ++after_event;
    }
    return spans;
}
int report(const Registry &registry, const std::vector<Run> &runs, bool json, bool gate) {
    size_t clear = 0, exceptions_used = 0, broken = 0;
    const Instrument missing;
    if (json) std::cout << "{\"runs\":[";
    bool first = true;
    for (const auto &run : runs) {
        auto item = registry.find(run.serial);
        const auto spans = audit(run,item == registry.end() ? missing : item->second);
        std::map<std::string,int> days;
        for (const auto &s : spans) days[s.state] += s.end-s.start;
        const char *status;
        if (days["uncovered"]) { ++broken; status = "broken_coverage"; }
        else if (days["exception"]) { ++exceptions_used; status = "covered_with_exception"; }
        else { ++clear; status = "calibrated"; }
        if (json) {
            if (!first) std::cout << ',';
            std::cout << "{\"run_id\":" << safe(run.id) << ",\"serial\":" << safe(run.serial)
                      << ",\"status\":" << safe(status) << ",\"calibrated_days\":" << days["calibrated"]
                      << ",\"exception_days\":" << days["exception"] << ",\"uncovered_days\":" << days["uncovered"] << ",\"segments\":[";
        } else {
            std::cout << safe(run.id) << " " << safe(run.serial) << ": " << status
                      << " (" << days["calibrated"] << " certified, " << days["exception"] << " excepted, "
                      << days["uncovered"] << " uncovered days)\n";
        }
        bool head = true;
        for (const auto &s : spans) {
            const auto from = format(s.start), to = format(s.end-1);
            if (json) {
                if (!head) std::cout << ',';
                std::cout << "{\"from\":" << safe(from) << ",\"through\":" << safe(to)
                          << ",\"state\":" << safe(s.state) << ",\"basis\":" << safe(s.basis)
                          << ",\"certificate\":" << (s.certificate.empty()?"null":safe(s.certificate))
                          << ",\"approval_ref\":" << (s.approval.empty()?"null":safe(s.approval)) << '}';
            } else {
                std::cout << "  " << from << " through " << to << ": " << s.state << " (" << s.basis;
                if (!s.certificate.empty()) std::cout << " " << safe(s.certificate);
                if (!s.approval.empty()) std::cout << "; approval " << safe(s.approval);
                std::cout << ")\n";
            }
            head = false;
        }
        if (json) std::cout << "]}";
        first = false;
    }
    if (json) std::cout << "],\"summary\":{\"calibrated\":" << clear << ",\"with_exception\":" << exceptions_used
                        << ",\"broken_coverage\":" << broken << "}}\n";
    else std::cout << clear << " fully calibrated; " << exceptions_used << " covered with exceptions; " << broken << " with gaps\n";
    if (!std::cout) return 1;
    return gate && broken ? 2 : 0;
}
}

int main(int argc,char **argv) {
    try {
        std::map<std::string,std::string> paths;
        std::set<std::string> options;
        for (int i=1;i<argc;++i) {
            std::string arg = argv[i];
            if (!options.insert(arg).second) throw std::runtime_error("duplicate option");
            if (arg == "--help") {
                std::cout << "usage: calibration-audit --calibrations calibrations.csv --runs runs.csv "
                          << "[--exceptions exceptions.csv] [--json] [--fail-on-gap]\n";
                return 0;
            }
            if (arg == "--json" || arg == "--fail-on-gap") continue;
            if ((arg != "--calibrations" && arg != "--runs" && arg != "--exceptions") || i+1 == argc)
                throw std::runtime_error("unexpected option; see --help");
            paths[arg] = argv[++i];
        }
        auto open = [&](const std::string &name) {
            if (!paths.count(name)) throw std::runtime_error("missing " + name);
            std::ifstream f(paths.at(name),std::ios::binary);
            if (!f) throw std::runtime_error("cannot open file for " + name);
            return f;
        };
        Registry registry;
        auto c = open("--calibrations"), r = open("--runs");
        calibration(c,registry);
        if (paths.count("--exceptions")) {
            auto x = open("--exceptions");
            exceptions(x,registry);
        }
        return report(registry,measurements(r),options.count("--json"),options.count("--fail-on-gap"));
    } catch (const std::exception &error) {
        std::cerr << "calibration-audit: " << error.what() << '\n';
        return 1;
    }
}
