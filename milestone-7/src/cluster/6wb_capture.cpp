// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "6wb_capture.hpp"
#include "6wb_hbtd.hpp"
#include "nbt_env.hpp"

#include <cstdarg>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <limits>
#include <map>
#include <signal.h>
#include <sys/stat.h>

using namespace nbt::hbtd;

namespace {

const char kDiagnosis[] = "MapViewer_Debug_performDiagnosis";
const char kCenter[] = "MapViewer_request_MapView_setLookAtPosition";
const std::string kNavigation = "NavigationBasic";
const size_t kMaxKml = 8 * 1024 * 1024;
const int32_t kMinNativeInt = std::numeric_limits<int32_t>::min();
const int32_t kMaxNativeInt = std::numeric_limits<int32_t>::max();

enum TraceType {
    kStartOutput = 0, kPing = 3, kTraceCommand = 19, kCallbackDescription = 26,
    kParameterDescription = 27, kInvoke = 29, kResult = 30, kParameterValue = 31, kCallbackDescriptionV2 = 42
};

std::string value(const char* key, const char* fallback = "") {
    const char* result = getenv(key);
    return result && *result ? result : fallback;
}

void log(const char* format, ...) {
    static const bool enabled = nbt::junctionDriveTest() || value("NBT_6WB_JUNCTION_LOG") != "0";
    if (!enabled) return;
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

long integer(const std::string& str, long low, long high, const char* label) {
    char* end;
    errno = 0;
    const long number = strtol(str.c_str(), &end, 10);
    if (str.empty() || *end || errno || number < low || number > high)
        throw std::runtime_error(std::string("invalid ") + label);
    return number;
}

double decimal(const std::string& str, double low, double high, const char* label) {
    char* end;
    errno = 0;
    const double number = strtod(str.c_str(), &end);
    if (str.empty() || *end || errno || !(number >= low && number <= high))
        throw std::runtime_error(std::string("invalid or missing ") + label);
    return number;
}

std::string basename(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }

uint32_t navigationPid() {
    const std::string configured = value("NBT_6WB_HBTD_PID");
    if (!configured.empty()) return integer(configured, 1, kMaxNativeInt, "NavigationBasic PID");

    FILE* processList = popen("pidin ar", "r");
    if (!processList) throw systemError("pidin ar");
    char line[2048], process[512];
    unsigned pid = 0, candidate = 0, matches = 0;
    while (fgets(line, sizeof(line), processList)) {
        if (sscanf(line, "%u %511s", &candidate, process) == 2 && basename(process) == kNavigation) {
            pid = candidate;
            ++matches;
        }
    }
    const int status = pclose(processList);
    if (status != 0 || !matches) throw std::runtime_error("NavigationBasic is not running (pidin ar)");
    if (matches != 1) throw std::runtime_error("multiple NavigationBasic processes; specify NBT_6WB_HBTD_PID");
    return pid;
}

std::string textAt(const Bytes& data, size_t offset) {
    if (offset >= data.size()) return std::string();
    const Bytes::const_iterator first = data.begin() + offset;
    const Bytes::const_iterator end = std::find(first, data.end(), 0);
    return end == data.end() ? std::string() : std::string(first, end);
}

struct Callback {
    int index;
    size_t count;
    std::vector<std::pair<std::string, unsigned> > parameters;
    Callback() : index(-1), count(0) {}
    bool ready() const { return index >= 0 && parameters.size() == count; }
};

void openOutput(Connection& trace) {
    trace.sendMessage(kStartOutput, 0, Bytes(1, 1));
    Bytes cookie;
    put32(cookie, (uint32_t)getpid());
    trace.sendMessage(kPing, 0, cookie);
    const uint64_t until = nowMs() + 1800;
    for (;;) {
        const Message reply = trace.readMessage(until);
        if (reply.type == kPing && reply.sub == 1 && reply.body == cookie) return;
    }
}

void findCallbacks(Connection& trace, uint32_t pid, Callback& diagnosis, Callback* center) {
    // Trace-server command 8 asks registered processes for callback descriptions.
    // Indices belong to the running process and can change with firmware.
    log("[6WBJ][HBTD] requesting callback descriptions for NavigationBasic pid=%u\n", pid);
    trace.sendMessage(kTraceCommand, 8, Bytes(4, 0));
    const uint64_t until = nowMs() + 3500;
    while (!diagnosis.ready() || (center && !center->ready())) {
        const Message message = trace.readMessage(until);
        const Bytes& body = message.body;
        if (body.size() < 7 || le32(body, 0) != pid) continue;
        const int index = le16(body, 4);
        if (message.type == kCallbackDescription || message.type == kCallbackDescriptionV2) {
            const std::string name = textAt(body, 10);
            Callback* callback = name == kDiagnosis ? &diagnosis : name == kCenter ? center : NULL;
            if (!callback) continue;
            callback->index = index;
            callback->count = body[6];
            callback->parameters.clear();
        } else if (message.type == kParameterDescription) {
            Callback* callback = index == diagnosis.index ? &diagnosis : center && index == center->index ? center : NULL;
            if (callback && !callback->ready()) callback->parameters.push_back(std::make_pair(textAt(body, 6), message.sub));
        }
    }
    log("[6WBJ][HBTD] callbacks resolved diagnosis=%d center=%d\n", diagnosis.index, center ? center->index : -1);
}

typedef std::map<std::string, std::string> Arguments;

void invoke(Connection& trace, uint32_t pid, uint16_t transaction, const Callback& callback, const Arguments& args) {
    if (callback.count != args.size()) throw std::runtime_error("unexpected MapViewer callback signature");
    std::vector<Bytes> payloads;
    for (size_t i = 0; i < callback.count; ++i) {
        const std::pair<std::string, unsigned>& parameter = callback.parameters[i];
        const Arguments::const_iterator found = args.find(parameter.first);
        if (found == args.end() || (parameter.second != 1 && parameter.second != 2))
            throw std::runtime_error("unexpected MapViewer parameter " + parameter.first);
        Bytes parameterValue;
        put16(parameterValue, 0); // parameter row
        put16(parameterValue, transaction);
        const std::string& str = found->second;
        if (parameter.second == 1) {
            put32(parameterValue, (uint32_t)integer(str, kMinNativeInt, kMaxNativeInt, parameter.first.c_str()));
        } else {
            parameterValue.insert(parameterValue.end(), str.begin(), str.end());
            parameterValue.push_back(0);
        }
        payloads.push_back(parameterValue);
    }
    Bytes request;
    put32(request, pid);
    put16(request, callback.index);
    put16(request, transaction);
    put32(request, 0); // callback selector argument, unused by these two MapViewer callbacks
    put16(request, payloads.size());
    request.push_back(payloads.size()); // number of argument slots in one row
    trace.sendMessage(kInvoke, 0, request);
    for (size_t i = 0; i < payloads.size(); ++i) trace.sendMessage(kParameterValue, i, payloads[i]);

    const uint64_t until = nowMs() + 1500;
    for (;;) {
        const Message reply = trace.readMessage(until);
        const Bytes& body = reply.body;
        if (reply.type != kResult || body.size() != 16 || le32(body, 0) != pid ||
            le32(body, 4) != (uint32_t)callback.index || le16(body, 8) != transaction) continue;
        const int32_t result = le32(body, 12);
        log("[6WBJ][HBTD] pid=%u callback=%d transaction=%u result=%d\n", pid, callback.index, transaction, result);
        if (result) {
            char error[96];
            snprintf(error, sizeof(error), "NavigationBasic rejected the MapViewer callback (status %d)", result);
            throw std::runtime_error(error);
        }
        return;
    }
}

class CaptureLock {
public:
    CaptureLock() : fd_(open("/tmp/nbt-map-kml.lock", O_WRONLY | O_CREAT, 0600)) {
        if (fd_ == -1) throw systemError("capture lock");
        struct flock lock = {};
        lock.l_type = F_WRLCK;
        lock.l_whence = SEEK_SET;
        if (fcntl(fd_, F_SETLK, &lock) != 0) {
            const std::runtime_error error = systemError("capture already in progress");
            close(fd_);
            throw error;
        }
    }
    ~CaptureLock() { close(fd_); }
private:
    int fd_;
};

struct Stamp {
    ino_t ino;
    off_t size;
    time_t modified;
    explicit Stamp(const struct stat& st) : ino(st.st_ino), size(st.st_size), modified(st.st_mtime) {}
    bool operator==(const Stamp& that) const { return ino == that.ino && size == that.size && modified == that.modified; }
};
typedef std::map<std::string, Stamp> Files;

void listDumps(const std::string& path, const std::string& name, Files& files, unsigned depth = 0) {
    if (depth > 4) return;
    DIR* dir = opendir(path.c_str());
    if (!dir) {
        if (errno == ENOENT) return;
        throw systemError(path);
    }
    try {
        while (dirent* entry = readdir(dir)) {
            const std::string filename(entry->d_name);
            if (filename == "." || filename == ".." || (!depth && filename.compare(0, 8, "mapDiag-") != 0)) continue;
            const std::string full = path + "/" + filename;
            struct stat st;
            if (lstat(full.c_str(), &st) == -1) continue;
            if (S_ISDIR(st.st_mode)) listDumps(full, name, files, depth + 1);
            else if (depth && S_ISREG(st.st_mode) && filename.size() > 4 &&
                     filename.compare(filename.size() - 4, 4, ".kml") == 0 && (name.empty() || name == filename))
                files.insert(std::make_pair(full, Stamp(st)));
        }
    } catch (...) {
        closedir(dir);
        throw;
    }
    closedir(dir);
}

bool readCapture(const std::string& path, off_t size, std::string& data) {
    if (size <= 0 || uint64_t(size) > kMaxKml) return false;
    std::ifstream input(path.c_str(), std::ios::binary);
    data.resize(size);
    if (!input.read(&data[0], size)) return false;
    const size_t root = data.find("<kml");
    const size_t end = data.rfind("</kml>");
    return input.peek() == EOF && root < 8192 && end != std::string::npos &&
        data.find_first_not_of(" \t\r\n", end + 6) == std::string::npos;
}

void publishCapture(const std::string& output, const std::string& data) {
    const std::string pattern = output + ".tmp.XXXXXX";
    std::vector<char> temp(pattern.begin(), pattern.end());
    temp.push_back(0);
    int fd = mkstemp(&temp[0]);
    if (fd == -1) throw systemError("create KML beside " + output);
    try {
        size_t written = 0;
        while (written < data.size()) {
            const ssize_t count = write(fd, data.data() + written, data.size() - written);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) throw systemError("write KML");
            written += count;
        }
        const int status = close(fd);
        fd = -1;
        if (status != 0) throw systemError("close KML");
        if (link(&temp[0], output.c_str()) != 0) throw systemError("publish KML " + output);
    } catch (...) {
        if (fd != -1) close(fd);
        unlink(&temp[0]);
        throw;
    }
    unlink(&temp[0]);
}

void awaitCapture(const std::string& directory, const std::string& name, const Files& before,
                  const std::string& output, bool drive) {
    const uint64_t until = nowMs() + 3500;
    Files previous;
    while (nowMs() < until) {
        Files current, changed;
        listDumps(directory, name, current);
        for (Files::const_iterator it = current.begin(); it != current.end(); ++it) {
            const Files::const_iterator old = before.find(it->first);
            if (old == before.end() || !(old->second == it->second)) changed.insert(*it);
        }
        if (changed.size() > (drive ? nbt::kombinav::wbjunction::kMaxCaptureViews : 1)) {
            for (Files::const_iterator it = changed.begin(); it != changed.end(); ++it)
                fprintf(stderr, "[6WBJ][HBTD] capture candidate %s\n", it->first.c_str());
            throw std::runtime_error("multiple KML files; select NBT_6WB_HBTD_KML_BASENAME");
        }
        if (!changed.empty() && changed == previous) {
            std::vector<std::string> contents(changed.size());
            size_t complete = 0;
            for (Files::const_iterator file = changed.begin(); file != changed.end(); ++file) {
                if (!readCapture(file->first, file->second.size, contents[complete])) break;
                ++complete;
            }
            if (complete == changed.size()) {
                unsigned view = 0;
                for (Files::const_iterator file = changed.begin(); file != changed.end(); ++file, ++view) {
                    const std::string target = nbt::kombinav::wbjunction::capturePath(output, view);
                    publishCapture(target, contents[view]);
                    log("[6WBJ][HBTD] captured %s bytes=%u output=%s\n", file->first.c_str(),
                        (unsigned)contents[view].size(), target.c_str());
                }
                return;
            }
        }
        previous.swap(changed);
        const timespec delay = {0, 200000000};
        nanosleep(&delay, NULL);
    }
    throw std::runtime_error("NavigationBasic produced no complete new KML in " + directory);
}

Arguments camera(const char* latitude, const char* longitude, const char* metres) {
    const std::string view = value("NBT_6WB_HBTD_VIEW");
    if (view.empty() || view.size() > 128) throw std::runtime_error("set NBT_6WB_HBTD_VIEW to a verified independent view");
    const double units = decimal(value("NBT_6WB_HBTD_UNITS_PER_DEGREE"), 1, kMaxNativeInt / 180.0 + 1,
                                 "native coordinate units per degree");
    const double scale = decimal(value("NBT_6WB_HBTD_SCALE"), 0.001, 1e9, "native view scale");
    const double configuredRadius = decimal(value("NBT_6WB_HBTD_VIEW_RADIUS_M"), 1, 100000, "verified native view radius in metres");
    if (decimal(metres, 1, 100000, "capture radius") > configuredRadius)
        throw std::runtime_error("requested radius exceeds configured native view coverage");

    Arguments args;
    args["sViewId"] = view;
    const double lon = decimal(longitude, -180, 180, "longitude");
    const double lat = decimal(latitude, -90, 90, "latitude");
    char number[32];
    snprintf(number, sizeof(number), "%.0f", lon == 180 ? -180 * units : lon * units);
    args["iLongitude"] = number;
    snprintf(number, sizeof(number), "%.0f", lat * units);
    args["iLatitude"] = number;
    args["fAltitude"] = args["fHeading"] = args["fTilt"] = "0";
    snprintf(number, sizeof(number), "%.9g", scale);
    args["fScale"] = number;
    return args;
}

} // namespace

int nbt::kombinav::wbjunction::nativeCaptureMain(int argc, char** argv) {
    const bool probe = argc == 2 && !strcmp(argv[1], "--probe");
    const bool dump = argc == 3 && !strcmp(argv[1], "--dump");
    const bool drive = argc == 6 && !strcmp(argv[1], "--drive");
    const bool calibrated = !value("NBT_6WB_HBTD_VIEW").empty() && !value("NBT_6WB_HBTD_UNITS_PER_DEGREE").empty() &&
        !value("NBT_6WB_HBTD_SCALE").empty() && !value("NBT_6WB_HBTD_VIEW_RADIUS_M").empty();
    bool centered = argc == 5 || (drive && calibrated);
    if (!probe && !dump && !drive && !centered) {
        fprintf(stderr, "Usage: %s --probe | --dump OUTPUT.kml | [--drive] LAT LON RADIUS_M OUTPUT.kml\n", argv[0]);
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);
    try {
        const unsigned port = integer(value("NBT_6WB_HBTD_PORT", "65200"), 1, 65535, "HBTD port");
        log("[6WBJ][HBTD] connect 127.0.0.1:%u mode=%s\n", port, probe ? "probe" : centered ? "center" : "dump");
        if (probe) {
            Connection trace(port);
            openOutput(trace);
            puts("[6WBJ][HBTD] trace server replied to ping");
            return 0;
        }
        Arguments position;
        char** coordinates = argv + (drive ? 2 : 1);
        if (centered) {
            try {
                position = camera(coordinates[0], coordinates[1], coordinates[2]);
            } catch (const std::exception& error) {
                if (!drive) throw;
                log("[6WBJ][HBTD] using existing views: %s\n", error.what());
                centered = false;
            }
        } else if (drive) log("[6WBJ][HBTD] using existing map views (independent view calibration incomplete)\n");
        const std::string output(argv[argc-1]);
        struct stat existing;
        if (lstat(output.c_str(), &existing) == 0) throw std::runtime_error("output already exists: " + output);
        if (errno != ENOENT) throw systemError(output);
        const std::string directory = value("NBT_6WB_HBTD_DUMP_DIR", "/var/dumps");
        const std::string name = value("NBT_6WB_HBTD_KML_BASENAME");
        if (name.find('/') != std::string::npos) throw std::runtime_error("KML selection requires a basename");
        const CaptureLock lock;
        const uint32_t pid = navigationPid();
        Files before;
        listDumps(directory, name, before);
        Connection trace(port);
        openOutput(trace);
        Callback diagnosis, center;
        try {
            findCallbacks(trace, pid, diagnosis, centered ? &center : NULL);
        } catch (const std::exception& error) {
            if (!drive || !centered || !diagnosis.ready()) throw;
            log("[6WBJ][HBTD] using existing views: center callback unavailable (%s)\n", error.what());
            centered = false;
        }
        uint16_t transaction = (uint16_t)getpid();
        if (centered) {
            log("[6WBJ][HBTD] center view=%s gps=%s,%s radius_m=%s scale=%s\n",
                position.at("sViewId").c_str(), coordinates[0], coordinates[1], coordinates[2], position.at("fScale").c_str());
            try {
                invoke(trace, pid, ++transaction, center, position);
                const timespec renderDelay = {0, 400000000};
                nanosleep(&renderDelay, NULL);
            } catch (const std::exception& error) {
                if (!drive) throw;
                log("[6WBJ][HBTD] using existing views: center command failed (%s)\n", error.what());
            }
        }
        Arguments options;
        options["sOverrideFunctionList"] = "kml";
        log("[6WBJ][HBTD] %s kml dump_dir=%s existing=%u\n", kDiagnosis, directory.c_str(), (unsigned)before.size());
        invoke(trace, pid, ++transaction, diagnosis, options);
        awaitCapture(directory, name, before, output, drive);
    } catch (const std::exception& error) {
        fprintf(stderr, "[6WBJ][HBTD] %s\n", error.what());
        return 1;
    }
    return 0;
}
