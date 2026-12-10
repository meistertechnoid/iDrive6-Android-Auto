// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "cluster/6wb_junction.hpp"
#include "cluster/6wb_capture.hpp"
#include "cluster/6wb_route.hpp"
#include "nbt_env.hpp"
#include "nbt_paths.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <errno.h>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <spawn.h>
#include <sstream>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>

extern char** environ;

namespace nbt { namespace kombinav { namespace wbjunction {
namespace {

const double kPi = 3.14159265358979323846;
const double kMetresPerE7 = 0.011131949;
const double kMaxSearch = 450.0;
const int kMaxKml = 8 * 1024 * 1024;
const size_t kMaxStates = 8192;
const size_t kMaxPicture = 28;

std::string env(const char* key) {
    const char* value = getenv(key);
    return value ? value : "";
}

std::string trim(const std::string& value) {
    const char* ws = " \t\r\n";
    const size_t first = value.find_first_not_of(ws);
    return first == std::string::npos ? std::string() : value.substr(first, value.find_last_not_of(ws) - first + 1);
}

double rounded(double value) { return value < 0 ? ceil(value - 0.5) : floor(value + 0.5); }

bool coordinate(const std::string& token, Coord& point) {
    const char* start = token.c_str();
    char* end;
    const double lon = strtod(start, &end);
    if (end == start || *end != ',' || !(lon >= -180 && lon <= 180)) return false;
    start = end + 1;
    const double lat = strtod(start, &end);
    if (end == start || (*end && *end != ',') || !(lat >= -90 && lat <= 90)) return false;
    double altitude = 0;
    if (*end) {
        start = end + 1;
        altitude = strtod(start, &end);
        if (end == start || *end || !(altitude >= -12000 && altitude <= 100000)) return false;
    }
    point = Coord((int32_t)rounded(lat * 1e7), (int32_t)rounded(lon * 1e7), (int32_t)rounded(altitude * 10));
    return true;
}

// The QNX firmware ships libexpat.so.2. Resolve just the C functions needed
// here so legacy QNX SDKs and configurations which never enable 6WB still build.
struct Xml {
    typedef void* Parser;
    typedef void (*Start)(void*, const char*, const char**);
    typedef void (*End)(void*, const char*);
    typedef void (*Text)(void*, const char*, int);
    typedef void (*Dtd)(void*, const char*, const char*, const char*, int);
    void* library;
    Parser (*create)(const char*);
    void (*destroy)(Parser);
    void (*data)(Parser, void*);
    void (*elements)(Parser, Start, End);
    void (*characters)(Parser, Text);
    void (*doctype)(Parser, Dtd);
    int (*parse)(Parser, const char*, int, int);
    int (*stop)(Parser, unsigned char);

    Xml() : library(dlopen("libexpat.so.2", RTLD_NOW | RTLD_LOCAL)), create(NULL), destroy(NULL), data(NULL),
            elements(NULL), characters(NULL), doctype(NULL), parse(NULL), stop(NULL) {
#ifdef __APPLE__
        if (!library) library = dlopen("/usr/lib/libexpat.1.dylib", RTLD_NOW | RTLD_LOCAL);
#elif !defined(__QNXNTO__)
        if (!library) library = dlopen("libexpat.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
        if (!library) return;
        load("XML_ParserCreate", create);
        load("XML_ParserFree", destroy);
        load("XML_SetUserData", data);
        load("XML_SetElementHandler", elements);
        load("XML_SetCharacterDataHandler", characters);
        load("XML_SetStartDoctypeDeclHandler", doctype);
        load("XML_Parse", parse);
        load("XML_StopParser", stop);
    }
    ~Xml() { if (library) dlclose(library); }

    template <typename T> void load(const char* name, T& out) {
        out = reinterpret_cast<T>(dlsym(library, name));
    }
    bool ready() const { return create && destroy && data && elements && characters && doctype && parse && stop; }
};

const char* localName(const char* name) {
    const char* colon = strrchr(name, ':');
    return colon ? colon + 1 : name;
}

const char* attribute(const char** attributes, const char* name) {
    for (size_t i = 0; attributes[i]; i += 2)
        if (!strcmp(localName(attributes[i]), name)) return attributes[i + 1];
    return "";
}

struct Collector {
    struct Scope {
        size_t depth, lines;
        std::string name;
        explicit Scope(size_t d) : depth(d), lines(0) {}
    };
    Xml& xml;
    Xml::Parser parser;
    const std::string& wanted;
    const bool trace, bmdStyle;
    Map& map;
    std::vector<std::string> stack;
    std::vector<Scope> scopes;
    std::vector<Road> roads;
    std::string field, property, placemark, style;
    size_t capture, depth, lines, rejected, malformedPlacemark;
    int direction, layer;
    bool explicitLayer, selected, matchedLayer, kml;
    const char* error;

    Collector(Xml& x, Xml::Parser p, const std::string& w, bool t, Map& m, bool bmd)
        : xml(x), parser(p), wanted(w), trace(t), bmdStyle(bmd && w.empty()), map(m),
          capture(0), depth(0), lines(0), rejected(0), malformedPlacemark(0),
          direction(0), layer(0), explicitLayer(false), selected(false), matchedLayer(false), kml(false), error(NULL) {}

    void open(const char* name, const char** attributes) {
        const std::string tag(localName(name));
        stack.push_back(tag);
        const size_t n = stack.size();
        if (n > 96) { abort("KML nesting too deep"); return; }
        if (n == 1) kml = tag == "kml";
        if (tag == "Document" || tag == "Folder") scopes.push_back(Scope(n));
        if (tag == "Placemark") {
            depth = n;
            direction = layer = 0;
            explicitLayer = false;
            selected = false;
            malformedPlacemark = 0;
            roads.clear();
            placemark.clear();
            style.clear();
            for (size_t i = 0; i < scopes.size(); ++i)
                if (!wanted.empty() && scopes[i].name == wanted) selected = true;
        }
        if (tag == "Data" || tag == "SimpleData") property = attribute(attributes, "name");
        if (n > 1 && ((tag == "coordinates" && stack[n-2] == "LineString") || tag == "name" || tag == "styleUrl" ||
                      tag == "value" || tag == "SimpleData")) {
            field.clear();
            capture = n;
        }
    }

    void close() {
        const size_t n = stack.size();
        const std::string& tag = stack.back();
        if (n == capture) {
            if (tag == "name") {
                if (!scopes.empty() && scopes.back().depth + 1 == n) {
                    scopes.back().name = trim(field);
                    matchedLayer = matchedLayer || scopes.back().name == wanted;
                    if (trace) printf("[6WBJ][NBT] layer=%s selected=%d\n", scopes.back().name.c_str(),
                                      (int)(scopes.back().name == wanted));
                } else if (depth && n == depth + 1) placemark = trim(field);
            } else if (tag == "coordinates") {
                ++lines;
                for (size_t i = 0; i < scopes.size(); ++i) ++scopes[i].lines;
                if (depth && (selected || bmdStyle)) {
                    std::istringstream stream(field);
                    std::string token;
                    Road road;
                    while (stream >> token) {
                        Coord point;
                        if (!coordinate(token, point)) { road.points.clear(); break; }
                        if (road.points.empty() || !(road.points.back() == point)) road.points.push_back(point);
                    }
                    if (road.points.size() > 1) roads.push_back(road);
                    else ++malformedPlacemark;
                }
            } else if (tag == "styleUrl" && depth && n == depth + 1) {
                style = trim(field);
            } else if (depth && property == "oneway") {
                const std::string value = trim(field);
                direction = value == "-1" ? -1 : (value == "yes" || value == "true" || value == "1" ? 1 : 0);
            } else if (depth && property == "layer") {
                const std::string value = trim(field);
                char* end;
                const long candidate = strtol(value.c_str(), &end, 10);
                explicitLayer = !value.empty() && !*end && candidate >= -100 && candidate <= 100;
                layer = explicitLayer ? (int)candidate : 0;
            }
            capture = 0;
        }
        if (tag == "Data" || tag == "SimpleData") property.clear();
        if (tag == "Placemark") {
            // NavigationBasic's KML writer uses this style for BMD road lines.
            selected = selected || (bmdStyle && style == "#BmdRoadLineStyle");
            if (selected) rejected += malformedPlacemark;
            for (size_t i = 0; selected && i < roads.size(); ++i) {
                Road& road = roads[i];
                road.direction = direction;
                if (trace) printf("[6WBJ][NBT] road=%u name=%s style=%s points=%u oneway=%d has_level=%d level=%d\n",
                                  (unsigned)map.roads.size(), placemark.c_str(), style.c_str(), (unsigned)road.points.size(),
                                  direction, (int)explicitLayer, layer);
                for (size_t p = 0; p < road.points.size(); ++p) {
                    Coord& point = road.points[p];
                    if (explicitLayer) point.level = layer * 2000000;
                    if (trace) printf("[6WBJ][NBT] road=%u point=%u lat_e7=%d lon_e7=%d level_key=%d\n",
                                      (unsigned)map.roads.size(), (unsigned)p, point.lat, point.lon, point.level);
                }
                map.roads.push_back(road);
            }
            depth = 0;
        }
        if (!scopes.empty() && scopes.back().depth == n) {
            if (trace && scopes.back().lines)
                printf("[6WBJ][NBT] %s=%s line_strings=%u\n", tag.c_str(), scopes.back().name.c_str(),
                       (unsigned)scopes.back().lines);
            scopes.pop_back();
        }
        stack.pop_back();
    }

    void abort(const char* why) { error = why; xml.stop(parser, 0); }

    static void start(void* ctx, const char* name, const char** attributes) {
        Collector& self = *static_cast<Collector*>(ctx);
        try { self.open(name, attributes); } catch (...) { self.abort("KML allocation failed"); }
    }
    static void end(void* ctx, const char*) {
        Collector& self = *static_cast<Collector*>(ctx);
        try { self.close(); } catch (...) { self.abort("KML allocation failed"); }
    }
    static void text(void* ctx, const char* value, int len) {
        Collector& self = *static_cast<Collector*>(ctx);
        try {
            if (self.capture == self.stack.size() && self.capture) self.field.append(value, (size_t)len);
        } catch (...) { self.abort("KML allocation failed"); }
    }
    static void dtd(void* ctx, const char*, const char*, const char*, int) {
        static_cast<Collector*>(ctx)->abort("KML contains a document type");
    }
};

} // namespace

bool Coord::operator<(const Coord& other) const {
    if (lat != other.lat) return lat < other.lat;
    if (lon != other.lon) return lon < other.lon;
    return level < other.level;
}
bool Coord::operator==(const Coord& other) const { return lat == other.lat && lon == other.lon && level == other.level; }

bool readMap(const char* path, const std::string& roadLayer, bool trace, Map& map, std::string& error, bool allowBmdStyle) {
    map.roads.clear();
    error.clear();
    std::ifstream input(path, std::ios::binary);
    if (!input) { error = "cannot open KML"; return false; }
    Xml xml;
    if (!xml.ready()) { error = "libexpat unavailable"; return false; }
    Xml::Parser parser = xml.create(NULL);
    if (!parser) { error = "cannot allocate KML parser"; return false; }
    Map result;
    Collector collector(xml, parser, roadLayer, trace, result, allowBmdStyle);
    xml.data(parser, &collector);
    xml.elements(parser, Collector::start, Collector::end);
    xml.characters(parser, Collector::text);
    xml.doctype(parser, Collector::dtd);
    char bytes[8192];
    int total = 0;
    bool ok = true;
    do {
        input.read(bytes, sizeof(bytes));
        const int length = (int)input.gcount();
        total += length;
        if (total > kMaxKml) { error = "KML exceeds size limit"; ok = false; break; }
        ok = xml.parse(parser, bytes, length, input.eof()) == 1;
    } while (ok && input);
    xml.destroy(parser);
    if (trace) printf("[6WBJ][NBT] KML path=%s bytes=%d lines=%u selected_roads=%u malformed_roads=%u\n",
                      path, total, (unsigned)collector.lines, (unsigned)result.roads.size(), (unsigned)collector.rejected);
    if (error.empty() && (!ok || input.bad() || !input.eof() || !collector.kml))
        error = collector.error ? collector.error : "invalid or incomplete KML";
    if (error.empty() && !collector.bmdStyle && (roadLayer.empty() || !collector.matchedLayer))
        error = "confirmed road layer not selected";
    if (error.empty() && collector.bmdStyle && result.roads.empty()) error = "no BMW BMD road lines in native KML";
    if (error.empty() && (result.roads.empty() || collector.rejected)) error = "road layer missing or malformed";
    if (!error.empty()) return false;
    map.roads.swap(result.roads);
    return true;
}

namespace {

struct XY {
    double x, y;
    XY(double a = 0, double b = 0) : x(a), y(b) {}
    XY operator+(const XY& b) const { return XY(x+b.x, y+b.y); }
    XY operator-(const XY& b) const { return XY(x-b.x, y-b.y); }
    XY operator*(double k) const { return XY(k*x, k*y); }
};

double dot(const XY& a, const XY& b) { return a.x*b.x + a.y*b.y; }
double length(const XY& a) { return sqrt(dot(a, a)); }
double angle(const XY& a, const XY& b) { return atan2(a.x*b.y - a.y*b.x, dot(a, b)) * 180/kPi; }

class Local {
public:
    explicit Local(const LocationFix& fix)
        : origin_(fix.lat_e7, fix.lon_e7), longitudeScale_(kMetresPerE7 * cos(fix.lat_e7 * (kPi/1.8e9))) {}
    XY point(const Coord& coord) const {
        double lon = (double)coord.lon - origin_.lon;
        if (lon > 1.8e9) lon -= 3.6e9;
        if (lon < -1.8e9) lon += 3.6e9;
        return XY(lon * longitudeScale_, ((double)coord.lat - origin_.lat) * kMetresPerE7);
    }
private:
    Coord origin_;
    double longitudeScale_;
};

struct Node {
    Coord coord;
    XY point;
    std::vector<size_t> outgoing;
    std::set<size_t> neighbours;
    Node(const Coord& c, const XY& p) : coord(c), point(p) {}
};
struct Edge {
    size_t from, to, road;
    double m;
    Edge(size_t f, size_t t, size_t r, double d) : from(f), to(t), road(r), m(d) {}
};

class Graph {
public:
    std::vector<Node> nodes;
    std::vector<Edge> edges;

    Graph(const Map& map, const Local& local, double range) {
        for (size_t road = 0; road < map.roads.size(); ++road) {
            const Road& r = map.roads[road];
            for (size_t i = 1; i < r.points.size(); ++i) {
                const Coord& a = r.points[i-1];
                const Coord& b = r.points[i];
                const XY p = local.point(a), q = local.point(b);
                if ((p.x < -range && q.x < -range) || (p.x > range && q.x > range) ||
                    (p.y < -range && q.y < -range) || (p.y > range && q.y > range)) continue;
                const double metres = length(q-p);
                if (metres < 0.1) continue;
                const size_t from = node(a, p), to = node(b, q);
                nodes[from].neighbours.insert(to);
                nodes[to].neighbours.insert(from);
                if (r.direction >= 0) add(from, to, road, metres);
                if (r.direction <= 0) add(to, from, road, metres);
            }
        }
    }
    XY vector(const Edge& edge) const { return nodes[edge.to].point - nodes[edge.from].point; }

private:
    std::map<Coord, size_t> byCoord_;
    size_t node(const Coord& c, const XY& p) {
        const std::pair<std::map<Coord, size_t>::iterator, bool> result =
            byCoord_.insert(std::make_pair(c, nodes.size()));
        if (result.second) nodes.push_back(Node(c, p));
        return result.first->second;
    }
    void add(size_t from, size_t to, size_t road, double metres) {
        const std::vector<size_t>& outgoing = nodes[from].outgoing;
        for (size_t i = 0; i < outgoing.size(); ++i) if (edges[outgoing[i]].to == to) return;
        nodes[from].outgoing.push_back(edges.size());
        edges.push_back(Edge(from, to, road, metres));
    }
};

struct Match {
    size_t edge;
    double fraction, error, score;
    Match(size_t e, double f, double d, double s) : edge(e), fraction(f), error(d), score(s) {}
    bool operator<(const Match& b) const { return score < b.score; }
};

bool snap(const Graph& graph, const XY& heading, const LocationFix& fix, bool trace, Match& match, std::string& reason) {
    const double limit = std::min(28.0, std::max(10.0, fix.accuracy_e3/1000.0 + 5.0));
    std::vector<Match> matches;
    for (size_t i = 0; i < graph.edges.size(); ++i) {
        const Edge& edge = graph.edges[i];
        const XY start = graph.nodes[edge.from].point;
        const XY line = graph.vector(edge);
        const double delta = fabs(angle(heading, line));
        if (delta > 45) continue;
        const double position = std::max(0.0, std::min(1.0, -dot(start, line)/(edge.m*edge.m)));
        const double error = length(start + line*position);
        if (error <= limit) matches.push_back(Match(i, position, error, error + delta/5.0));
    }
    if (matches.empty()) { reason = "GPS does not match an approach"; return false; }
    std::sort(matches.begin(), matches.end());
    match = matches.front();
    const Edge& best = graph.edges[match.edge];
    for (size_t i = 1; i < matches.size(); ++i) {
        const Edge& other = graph.edges[matches[i].edge];
        if (matches[i].score - match.score >= 4) break;
        if (other.road == best.road && (other.to == best.from || best.to == other.from)) continue;
        if (trace) printf("[6WBJ][MATCH] ambiguous_approach edge=%u other=%u score=%.2f/%.2f\n",
                          (unsigned)match.edge, (unsigned)matches[i].edge, match.score, matches[i].score);
        reason = "ambiguous GPS match";
        return false;
    }
    if (trace) printf("[6WBJ][MATCH] approach edge=%u road=%u fraction=%.3f error_m=%.2f score=%.2f candidates=%u\n",
                      (unsigned)match.edge, (unsigned)best.road, match.fraction, match.error, match.score,
                      (unsigned)matches.size());
    return true;
}

bool turnRange(int type, double& low, double& high) {
    switch (type) {
        case 3: case 4: case 25: case 26: low = 8; high = 65; return true;
        case 5: case 6: low = 12; high = 62; return true;
        case 7: case 8: low = 45; high = 130; return true;
        case 9: case 10: low = 115; high = 167; return true;
        case 13: case 14: case 15: case 16: case 17: case 18:
        case 21: case 22: case 23: case 24: low = 9; high = 160; return true;
        default: return false;
    }
}

struct State {
    size_t edge, parent;
    double distance;
    State(size_t e, size_t p, double d) : edge(e), parent(p), distance(d) {}
};
const size_t kNoParent = std::numeric_limits<size_t>::max();

bool revisits(const Graph& graph, const std::vector<State>& search, size_t index, size_t node) {
    for (size_t i = index; i != kNoParent; i = search[i].parent)
        if (graph.edges[search[i].edge].from == node) return true;
    return false;
}

bool findTurn(const Graph& graph, const Match& approach, const Input& input, bool trace,
              std::vector<State>& search, size_t& selected, size_t& exit, std::string& reason) {
    double low, high;
    if (!turnRange(input.type, low, high)) { reason = "unsupported AA maneuver type"; return false; }
    const double tolerance = 16.0 + std::min(22.0, input.metres * .10);
    const double lower = std::max(0.0, input.metres - tolerance), upper = input.metres + tolerance;
    const int sign = input.type % 2 ? 1 : -1;
    search.push_back(State(approach.edge, kNoParent, graph.edges[approach.edge].m * (1-approach.fraction)));
    selected = kNoParent;
    for (size_t i = 0; i < search.size(); ++i) {
        const State state = search[i];
        if (state.distance > upper) continue;
        const Edge& incoming = graph.edges[state.edge];
        const Node& junction = graph.nodes[incoming.to];
        for (size_t j = 0; j < junction.outgoing.size(); ++j) {
            const size_t edge = junction.outgoing[j];
            const Edge& next = graph.edges[edge];
            if (revisits(graph, search, i, next.to)) continue;
            if (state.distance >= lower && junction.neighbours.size() >= 3) {
                const double turn = angle(graph.vector(incoming), graph.vector(next));
                const bool valid = sign * turn >= low && sign * turn <= high;
                if (trace) printf("[6WBJ][MATCH] candidate lat_e7=%d lon_e7=%d level=%d approach=%u exit=%u dist_m=%.2f "
                                  "aa_m=%.2f turn=%.1f accepted=%d\n", junction.coord.lat, junction.coord.lon, junction.coord.level,
                                  (unsigned)state.edge, (unsigned)edge, state.distance, input.metres, turn, (int)valid);
                if (valid) {
                    if (selected != kNoParent) { reason = "multiple possible turns"; return false; }
                    selected = i;
                    exit = edge;
                }
            }
            const double distance = state.distance + next.m;
            if (distance <= upper) {
                if (search.size() == kMaxStates) { reason = "road graph search limit"; return false; }
                search.push_back(State(edge, i, distance));
            }
        }
    }
    if (selected != kNoParent) return true;
    reason = "no turn matches AA type and distance";
    return false;
}

std::vector<XY> routePath(const Graph& graph, const std::vector<State>& search, size_t match, size_t exit) {
    std::vector<XY> route;
    route.push_back(graph.nodes[graph.edges[search[match].edge].to].point);
    for (size_t i = match; i != kNoParent; i = search[i].parent)
        route.push_back(graph.nodes[graph.edges[search[i].edge].from].point);
    std::reverse(route.begin(), route.end());
    double remaining = 36;
    size_t edge = exit;
    while (remaining > 0) {
        const Edge& e = graph.edges[edge];
        const Node& next = graph.nodes[e.to];
        if (remaining <= e.m) {
            route.push_back(route.back() + graph.vector(e) * (remaining/e.m));
            break;
        }
        route.push_back(next.point);
        remaining -= e.m;
        if (next.neighbours.size() != 2) break;
        size_t sole = kNoParent;
        for (size_t i = 0; i < next.outgoing.size(); ++i) {
            const size_t candidate = next.outgoing[i];
            if (graph.edges[candidate].to != e.from) {
                if (sole != kNoParent) { sole = kNoParent; break; }
                sole = candidate;
            }
        }
        if (sole == kNoParent) break;
        edge = sole;
    }
    return route;
}

// Render in six design units per 6WB pixel. The existing wbroute arrowhead
// is sized in design units. Clip centre lines with room for their stroke.
struct Frame {
    hudterm::Rect box;
    XY centre, forward, right;
    double scale, halfX, halfY;

    Frame(const hudterm::Rect& b, const XY& c, const XY& h)
        : box(b), centre(c), forward(h * (1/length(h))), right(forward.y, -forward.x),
          scale(6.0 * std::min(b.x1-b.x0, b.y1-b.y0)/156.0),
          halfX(3.0*(b.x1-b.x0)-110), halfY(3.0*(b.y1-b.y0)-110) {}

    XY transform(const XY& p) const {
        const XY delta = p-centre;
        return XY(dot(delta, right)*scale, -dot(delta, forward)*scale);
    }

    static bool clipAxis(double limit, double start, double delta, double& low, double& high) {
        if (fabs(delta) < .001) return fabs(start) <= limit;
        const double a = (-limit-start)/delta, b = (limit-start)/delta;
        low = std::max(low, std::min(a,b));
        high = std::min(high, std::max(a,b));
        return low <= high;
    }

    bool clip(XY& a, XY& b) const {
        const XY d = b-a;
        double low = 0, high = 1;
        if (!clipAxis(halfX, a.x, d.x, low, high) || !clipAxis(halfY, a.y, d.y, low, high)) return false;
        b = a + d*high;
        a = a + d*low;
        return true;
    }

    void append(hudterm::Shape& shapes, uint8_t colour, hudterm::Picture& picture) const {
        for (size_t i = 0; i < shapes.size(); ++i) {
            hudterm::Poly& poly = shapes[i];
            for (size_t p = 0; p < poly.pts.size(); ++p) {
                poly.pts[p].x = (int16_t)((box.x0+box.x1)/2 + rounded(poly.pts[p].x/6.0));
                poly.pts[p].y = (int16_t)((box.y0+box.y1)/2 + rounded(poly.pts[p].y/6.0));
            }
            hudterm::Item item;
            item.colour = colour;
            item.poly = poly;
            picture.push_back(item);
        }
    }
};

void extend(hudterm::Path& path, const XY& point) {
    const hudterm::Point p = hudterm::shapes::pt((int)rounded(point.x), (int)rounded(point.y));
    if (path.pts.empty()) { path.pts.push_back(p); return; }
    const hudterm::Point last = path.pts.back();
    if (last.x == p.x && last.y == p.y) return;
    path.heads.push_back((int)rounded(atan2(p.x-last.x, last.y-p.y)*180/kPi));
    path.pts.push_back(p);
}

void strokes(const std::vector<XY>& points, const Frame& frame, bool arrow, hudterm::Shape& out) {
    hudterm::Path path;
    const int width = arrow ? 54 : 102;
    for (size_t i = 1; i < points.size(); ++i) {
        XY a = frame.transform(points[i-1]), b = frame.transform(points[i]);
        const XY end = b;
        const bool intersects = frame.clip(a, b);
        if (intersects) {
            extend(path, a);
            extend(path, b);
        }
        const bool atEnd = (i + 1 == points.size());
        const bool leaves = !intersects || fabs(b.x-end.x) > .01 || fabs(b.y-end.y) > .01;
        if (leaves || atEnd) {
            if (path.pts.size() >= 2) hudterm::wbroute::stroke(path, width, arrow && atEnd && !leaves, out);
            path = hudterm::Path();
        }
    }
}

} // namespace

bool pictureFor(const Map& map, const Input& input, const hudterm::Rect& box, bool trace,
                hudterm::Picture& picture, std::string& reason) {
    picture.clear();
    if (!(input.metres >= 0 && input.metres <= kMaxSearch)) { reason = "distance outside search range"; return false; }
    if (input.fixes.size() < 2) { reason = "GPS history needs a second fix"; return false; }
    const LocationFix& fix = input.fixes.back();
    if (!locationFresh(fix, (uint32_t)(uint64_t)(input.now * 1000))) { reason = "stale GPS"; return false; }
    const Local local(fix);
    XY heading;
    for (size_t i = input.fixes.size()-1; i-- > 0;) {
        const LocationFix& prior = input.fixes[i];
        if (fix.rx_ms - prior.rx_ms > 9000) break;
        heading = local.point(Coord(prior.lat_e7, prior.lon_e7)) * -1;
        if (length(heading) >= 6) break;
    }
    if (length(heading) < 6) { reason = "GPS history has no reliable direction"; return false; }

    const Graph graph(map, local, input.metres+110);
    if (trace) printf("[6WBJ][MATCH] step=%u pos=%u type=%d aa_m=%.2f nodes=%u directed_edges=%u course=%.1f\n",
                      input.step, input.position, input.type, input.metres, (unsigned)graph.nodes.size(),
                      (unsigned)graph.edges.size(), atan2(heading.x, heading.y)*180/kPi);
    Match approach(0,0,0,0);
    if (!snap(graph, heading, fix, trace, approach, reason)) return false;
    std::vector<State> search;
    size_t selected, exit = 0;
    if (!findTurn(graph, approach, input, trace, search, selected, exit, reason)) return false;
    const Edge& incoming = graph.edges[search[selected].edge];
    const XY junction = graph.nodes[incoming.to].point;
    const std::vector<XY> route = routePath(graph, search, selected, exit);
    const Frame frame(box, junction, graph.vector(graph.edges[approach.edge]));
    const XY tip = frame.transform(route.back());
    if (frame.halfX <= 0 || frame.halfY <= 0 || fabs(tip.x) > frame.halfX || fabs(tip.y) > frame.halfY) {
        reason = "6WB arrow tip outside buffer";
        return false;
    }
    hudterm::Shape grey, white;
    for (size_t i = 0; i < map.roads.size(); ++i) {
        std::vector<XY> line;
        const Road& road = map.roads[i];
        for (size_t p = 0; p < road.points.size(); ++p) line.push_back(local.point(road.points[p]));
        strokes(line, frame, false, grey);
        if (grey.size() > kMaxPicture) break;
    }
    strokes(route, frame, true, white);
    if (white.empty() || grey.empty() || grey.size()+white.size() > kMaxPicture) {
        reason = "6WB picture outside limits";
        return false;
    }
    frame.append(grey, 3, picture);
    frame.append(white, 4, picture);
    if (trace) printf("[6WBJ][MATCH] selected step=%u node=%u incoming=%u exit=%u route_points=%u grey=%u white=%u\n",
                      input.step, (unsigned)incoming.to, (unsigned)search[selected].edge, (unsigned)exit,
                      (unsigned)route.size(), (unsigned)grey.size(), (unsigned)white.size());
    reason = "unique turn";
    return true;
}

namespace {

bool sameBox(const hudterm::Rect& a, const hudterm::Rect& b) {
    return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}

bool samePicture(const hudterm::Picture& a, const hudterm::Picture& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].colour != b[i].colour || a[i].poly.type != b[i].poly.type || a[i].poly.pts.size() != b[i].poly.pts.size())
            return false;
        for (size_t p = 0; p < a[i].poly.pts.size(); ++p) {
            const hudterm::Point& first = a[i].poly.pts[p];
            const hudterm::Point& second = b[i].poly.pts[p];
            if (first.x != second.x || first.y != second.y) return false;
        }
    }
    return true;
}

struct ExportFile {
    std::string directory;
    std::string file;
    explicit ExportFile(bool retainBesideDaemon) {
#if defined(__QNX__) || defined(__QNXNTO__)
        if (retainBesideDaemon) {
            if (createIn(nbt::appDir())) return;
            printf("[6WBJ][DRIVE] cannot stage KML in %s: %s. Trying %s\n",
                   nbt::appDir(), strerror(errno), nbt::dataDir());
        }
        nbt::makeDataDir();
        createIn(nbt::dataDir());
#else
        (void)retainBesideDaemon;
        createIn("/tmp");
#endif
    }
    ~ExportFile() {
        if (file.empty()) return;
        for (unsigned view = 0; view < kMaxCaptureViews; ++view) unlink(capturePath(file, view).c_str());
        rmdir(directory.c_str());
    }

private:
    bool createIn(const std::string& root) {
        struct timespec time = {};
        clock_gettime(CLOCK_MONOTONIC, &time);
        for (unsigned attempt = 0; attempt < 8; ++attempt) {
            char leaf[80];
            snprintf(leaf, sizeof(leaf), "/nbt-6wb-map.%ld.%ld.%ld.%u", (long)getpid(),
                     (long)time.tv_sec, (long)time.tv_nsec, attempt);
            const std::string path = root + leaf;
            if (mkdir(path.c_str(), 0700) == 0) {
                directory = path;
                file = directory + "/native.kml";
                return true;
            }
            if (errno != EEXIST) break;
        }
        return false;
    }
};

bool exportMap(const std::string& exporter, bool internal, const Input& input, const std::string& file, bool trace,
               bool (*stopping)(void*), void* user, std::string& error) {
    const LocationFix& fix = input.fixes.back();
    char lat[24], lon[24], reach[24];
    snprintf(lat, sizeof(lat), "%.7f", fix.lat_e7/1e7);
    snprintf(lon, sizeof(lon), "%.7f", fix.lon_e7/1e7);
    snprintf(reach, sizeof(reach), "%.0f", input.metres + 110.0);
    if (trace) printf("[6WBJ][NBT] request step=%u pos=%u lat=%s lon=%s radius_m=%s exporter=%s output=%s\n",
                      input.step, input.position, lat, lon, reach, exporter.c_str(), file.c_str());
    char* command[] = {const_cast<char*>(exporter.c_str()), const_cast<char*>(kCaptureCommand),
                       const_cast<char*>("--drive"), lat, lon, reach, const_cast<char*>(file.c_str()), NULL};
    char* external[] = {command[0], lat, lon, reach, command[6], NULL};
    char** args = internal ? command : external;
    pid_t pid = -1;
    int spawnError = posix_spawn(&pid, exporter.c_str(), NULL, NULL, args, environ);
    if (spawnError == -1) spawnError = errno;
#ifdef __QNX__
    if (spawnError) {
        struct inheritance inherit = {};
        pid = spawn(exporter.c_str(), 0, NULL, &inherit, args, environ);
        spawnError = pid < 0 ? errno : 0;
    }
#endif
    if (spawnError) { error = std::string("native exporter launch: ") + strerror(spawnError); return false; }
    bool cancelled = false;
    for (int i = 0; i != 150; ++i) {
        int status = 0;
        const pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid) {
            if (trace) printf("[6WBJ][NBT] response step=%u pos=%u wait_status=%d\n", input.step, input.position, status);
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return true;
            error = "native exporter failed";
            return false;
        }
        if (result < 0 && errno != EINTR) { error = "cannot wait for native exporter"; return false; }
        cancelled = stopping(user);
        if (cancelled) break;
        const struct timespec delay = {0, 100000000};
        nanosleep(&delay, NULL);
    }
    kill(pid, SIGKILL);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
    error = cancelled ? "native export cancelled" : "native exporter timed out";
    return false;
}

void readCaptureViews(const std::string& base, const std::string& layer, bool drive, bool trace,
                      std::vector<Map>& maps, std::string& reason) {
#if defined(__QNX__) || defined(__QNXNTO__)
    const std::string archive = drive ? nbt::appFile("6wb-junction-last.kml").c_str() : "";
    unsigned retained = 0;
#endif
    unsigned view = 0;
    for (; view < kMaxCaptureViews; ++view) {
        const std::string path = capturePath(base, view);
        if (view && access(path.c_str(), F_OK) == -1) break;
        Map map;
        if (readMap(path.c_str(), layer, trace, map, reason, drive)) {
            maps.push_back(Map());
            maps.back().roads.swap(map.roads);
        }
        else if (trace) printf("[6WBJ][NBT] rejected view=%u path=%s reason=%s\n", view, path.c_str(), reason.c_str());
#if defined(__QNX__) || defined(__QNXNTO__)
        if (drive) {
            const std::string saved = capturePath(archive, view);
            if (rename(path.c_str(), saved.c_str()) == 0) {
                ++retained;
                printf("[6WBJ][DRIVE] capture view=%u saved=%s\n", view, saved.c_str());
            } else printf("[6WBJ][DRIVE] cannot retain %s as %s: %s\n", path.c_str(), saved.c_str(), strerror(errno));
        }
#endif
    }
#if defined(__QNX__) || defined(__QNXNTO__)
    if (retained && retained == view)
        for (; view < kMaxCaptureViews; ++view) unlink(capturePath(archive, view).c_str());
#endif
    if (!maps.empty()) reason.clear();
}

bool matchCaptureViews(const std::vector<Map>& maps, const Input& input, const hudterm::Rect& box, bool trace,
                       hudterm::Picture& result, std::string& reason) {
    bool ambiguous = false;
    for (size_t i = 0; i < maps.size(); ++i) {
        hudterm::Picture candidate;
        std::string decision;
        const bool found = pictureFor(maps[i], input, box, trace, candidate, decision);
        if (trace && maps.size() > 1)
            printf("[6WBJ][MATCH] step=%u pos=%u candidate_view=%u reason=%s\n",
                   input.step, input.position, (unsigned)i, decision.c_str());
        if (decision == "multiple possible turns" || decision == "ambiguous GPS match") ambiguous = true;
        if (result.empty()) {
            result.swap(candidate);
            reason = decision;
        } else if (found && !samePicture(result, candidate)) {
            ambiguous = true;
        }
    }
    if (ambiguous && maps.size() > 1) {
        result.clear();
        reason = "native views do not agree on an unambiguous turn";
    }
    return !result.empty();
}

} // namespace

Worker::Worker()
    : file_(env("NBT_6WB_JUNCTION_KML")), layer_(env("NBT_6WB_JUNCTION_ROADS")),
      exporter_(env("NBT_6WB_JUNCTION_EXPORTER")), driveTest_(nbt::junctionDriveTest()),
      trace_(driveTest_ || env("NBT_6WB_JUNCTION_LOG") != "0"),
      started_(false), stop_(false), pending_(false), active_(false), generation_(0), revision_(0),
      box_(), readyStep_(0), readyType_(0), readyTime_(0), waiting_("no active maneuver") {
    pthread_mutex_init(&mutex_, NULL);
    pthread_cond_init(&update_, NULL);
}

Worker::~Worker() {
    stop();
    pthread_cond_destroy(&update_);
    pthread_mutex_destroy(&mutex_);
}

void Worker::start() {
    if (started_) return;
    if (trace_) printf("[6WBJ] enabled=%d drive_test=%d source=%s file=%s road_layer=%s scope=6WB-cluster\n",
                      (int)enabled(), (int)driveTest_, !exporter_.empty() ? "custom exporter" : !file_.empty() ? "snapshot" :
                      driveTest_ ? "built-in BMW HBTD" : "none", file_.c_str(), layer_.c_str());
    if (!enabled()) return;
    stop_ = false;
    const int error = pthread_create(&thread_, NULL, entry, this);
    started_ = error == 0;
    if (error) printf("[6WBJ] cannot start map worker: %s\n", strerror(error));
}

void Worker::stop() {
    if (!started_) return;
    pthread_mutex_lock(&mutex_);
    stop_ = true;
    pending_ = active_ = false;
    ready_.clear();
    pthread_cond_signal(&update_);
    pthread_mutex_unlock(&mutex_);
    pthread_join(thread_, NULL);
    started_ = false;
}

void Worker::offer(const Input* input, const hudterm::Rect& box) {
    if (!started_) return;
    double low, high;
    const char* waiting = NULL;
    if (!input) waiting = "no active maneuver with a current position";
    else if (!turnRange(input->type, low, high)) waiting = "unsupported AA maneuver type";
    else if (!(input->metres >= 0 && input->metres <= kMaxSearch)) waiting = "distance outside search range";
    else if (input->fixes.size() < 2) waiting = "GPS history needs a second fix";
    else if (!locationFresh(input->fixes.back(), (uint32_t)(uint64_t)(input->now * 1000))) waiting = "stale GPS";
    else if (input->fixes.back().accuracy_e3 > 25000) waiting = "GPS accuracy exceeds 25 m";
    pthread_mutex_lock(&mutex_);
    const bool waitingChanged = (waiting == NULL) != (waiting_ == NULL) ||
        (waiting && waiting_ && strcmp(waiting, waiting_) != 0);
    waiting_ = waiting;
    if (waiting) {
        if (active_) ++generation_;
        active_ = pending_ = false;
        ready_.clear();
    } else {
        const bool changedStep = !active_ || input_.step != input->step || input_.type != input->type;
        if (changedStep) {
            ++generation_;
            ready_.clear();
        }
        if (changedStep || input_.position != input->position || input_.metres != input->metres ||
            input_.fixes.back().rx_ms != input->fixes.back().rx_ms || !sameBox(box_, box)) {
            input_ = *input;
            box_ = box;
            pending_ = true;
            pthread_cond_signal(&update_);
        }
        active_ = true;
    }
    pthread_mutex_unlock(&mutex_);
    if (trace_ && waitingChanged)
        printf("[6WBJ][INPUT] step=%u pos=%u type=%d distance_m=%.2f fixes=%u state=%s\n",
               input ? input->step : 0, input ? input->position : 0, input ? input->type : 0,
               input ? input->metres : -1.0, input ? (unsigned)input->fixes.size() : 0, waiting ? waiting : "ready");
}

bool Worker::picture(uint32_t step, int type, double now, hudterm::Picture& picture, uint64_t& revision) {
    if (!started_) return false;
    pthread_mutex_lock(&mutex_);
    const bool ready = active_ && !ready_.empty() && step == readyStep_ && type == readyType_ && now-readyTime_ <= 3.5;
    if (ready) {
        picture = ready_;
        revision = revision_;
    }
    pthread_mutex_unlock(&mutex_);
    return ready;
}

void* Worker::entry(void* self) {
    static_cast<Worker*>(self)->run();
    return NULL;
}

bool Worker::stopping(void* self) {
    Worker& worker = *static_cast<Worker*>(self);
    pthread_mutex_lock(&worker.mutex_);
    const bool stop = worker.stop_;
    pthread_mutex_unlock(&worker.mutex_);
    return stop;
}

void Worker::run() {
    std::vector<Map> maps;
    const bool internal = driveTest_ && exporter_.empty() && file_.empty();
    const std::string exporter = internal ? nbt::daemonPath() : exporter_;
    struct stat cached = {};
    bool haveStamp = false;
    LocationFix exportedAt;
    double exportedRadius = 0, retryAt = 0;
    std::string mapError, lastReason;
    uint64_t reported = 0;

    for (;;) {
        pthread_mutex_lock(&mutex_);
        while (!stop_ && !pending_) pthread_cond_wait(&update_, &mutex_);
        if (stop_) { pthread_mutex_unlock(&mutex_); return; }
        Input input(input_);
        const hudterm::Rect box = box_;
        const uint64_t generation = generation_;
        pending_ = false;
        pthread_mutex_unlock(&mutex_);

        if (exporter.empty()) {
            struct stat status;
            if (stat(file_.c_str(), &status) != 0 || !S_ISREG(status.st_mode)) {
                maps.clear();
                mapError = "no native KML snapshot";
                haveStamp = false;
            } else if (!haveStamp || status.st_dev != cached.st_dev || status.st_ino != cached.st_ino ||
                       status.st_mtime != cached.st_mtime || status.st_size != cached.st_size) {
                cached = status;
                haveStamp = true;
                if (trace_) printf("[6WBJ][NBT] snapshot file=%s bytes=%lld mtime=%lld\n", file_.c_str(),
                                   (long long)status.st_size, (long long)status.st_mtime);
                maps.clear();
                Map map;
                if (readMap(file_.c_str(), layer_, trace_, map, mapError, driveTest_)) maps.push_back(map);
            }
        } else {
            const LocationFix& fix = input.fixes.back();
            const double moved = length(Local(fix).point(Coord(exportedAt.lat_e7, exportedAt.lon_e7)));
            const bool covered = !maps.empty() && moved <= 65 && moved + input.metres + 45 <= exportedRadius &&
                                 (!internal || input.now < retryAt);
            if (!covered) {
                maps.clear();
                if (input.now >= retryAt) {
                    mapError.clear();
                    ExportFile dump(driveTest_);
                    if (dump.file.empty()) mapError = std::string("cannot create export directory: ") + strerror(errno);
                    else if (exportMap(exporter, internal, input, dump.file, trace_, stopping, this, mapError)) {
                        readCaptureViews(dump.file, layer_, driveTest_, trace_, maps, mapError);
                        if (!maps.empty()) {
                            exportedAt = fix;
                            exportedRadius = input.metres + 110;
                        }
                    }
                    struct timespec completed = {};
                    clock_gettime(CLOCK_MONOTONIC, &completed);
                    retryAt = completed.tv_sec + completed.tv_nsec / 1e9 + 8.0;
                } else if (mapError.empty()) mapError = "waiting for fresh native export";
            } else mapError.clear();
        }

        // A live capture can take seconds. Match against the current position if the turn is still active.
        pthread_mutex_lock(&mutex_);
        const bool current = active_ && generation == generation_ && sameBox(box, box_) && !stop_;
        if (current) input = input_;
        pthread_mutex_unlock(&mutex_);
        if (!current) {
            if (trace_) printf("[6WBJ][MATCH] step=%u pos=%u result=discarded reason=maneuver changed during capture\n",
                               input.step, input.position);
            continue;
        }
        struct timespec matching = {};
        clock_gettime(CLOCK_MONOTONIC, &matching);
        const double now = matching.tv_sec + matching.tv_nsec / 1e9;
        input.now = std::max(input.now, now);
        hudterm::Picture result;
        std::string reason = mapError;
        const bool found = mapError.empty() && matchCaptureViews(maps, input, box, trace_, result, reason);
        if (!found) result.clear();

        pthread_mutex_lock(&mutex_);
        if (active_ && generation == generation_ && sameBox(box, box_) && !stop_) {
            if (!samePicture(ready_, result)) ++revision_;
            ready_.swap(result);
            readyStep_ = input.step;
            readyType_ = input.type;
            readyTime_ = input.now;
        }
        pthread_mutex_unlock(&mutex_);
        if (trace_ || generation != reported || reason != lastReason) {
            printf("[6WBJ] step=%u pos=%u type=%d distance_m=%.2f result=%s reason=%s\n", input.step, input.position,
                   input.type, input.metres, found ? "junction" : "arrow", reason.c_str());
            reported = generation;
            lastReason = reason;
        }
    }
}

void traceAa(uint16_t message, const uint8_t* body, size_t len, uint32_t step, uint32_t position, double now) {
    printf("[6WBJ][AA] t=%.3f message=0x%04X step=%u pos=%u bytes=%u\n",
           now, message, step, position, (unsigned)len);
    const char* hex = "0123456789abcdef";
    for (size_t offset = 0; offset < len; offset += 80) {
        const size_t count = std::min((size_t)80, len-offset);
        char data[161];
        for (size_t i = 0; i < count; ++i) {
            data[i*2] = hex[body[offset+i] >> 4];
            data[i*2+1] = hex[body[offset+i] & 15];
        }
        data[count*2] = 0;
        printf("[6WBJ][AA] t=%.3f message=0x%04X step=%u pos=%u offset=%u hex=%s\n",
               now, message, step, position, (unsigned)offset, data);
    }
}

void traceFix(const LocationFix& fix) {
    printf("[6WBJ][GPS] origin=NBT_AA_LOCATION rx_ms=%u lat_e7=%d lon_e7=%d accuracy_e3=%u "
           "has_speed=%d speed_e3=%d has_bearing=%d bearing_e6=%d has_altitude=%d altitude_e2=%d\n",
           fix.rx_ms, fix.lat_e7, fix.lon_e7, fix.accuracy_e3, (int)fix.has_speed, fix.speed_e3,
           (int)fix.has_bearing, fix.bearing_e6, (int)fix.has_altitude, fix.altitude_e2);
}

} } }
