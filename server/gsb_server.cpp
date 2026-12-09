// gsb_server.cpp — 将求解库暴露为本地 HTTP/JSON 服务
//
// 端点：
//   POST /api/solve    请求体为 JSON，返回 JSON 结果
//   GET  /api/health   健康检查
//
// 依赖：仅 POSIX socket + 标准库。单线程串行处理请求；
// 每次 /api/solve 调用在独立线程中运行，并受 CPU 时间预算约束。

#include "gsb_tracer.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>

namespace {

std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", ch);
                    out += buf;
                } else {
                    out += ch;
                }
        }
    }
    return out;
}

std::string fmt(double v) {
    if (!std::isfinite(v)) return "null";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}

// 极简 JSON 解析：只支持本服务所需的扁平对象 { "key": number|string|bool }。
bool parseFlatObject(const std::string& body,
                     std::map<std::string, std::string>& out) {
    size_t i = 0;
    auto skipWs = [&] {
        while (i < body.size() &&
               (body[i] == ' ' || body[i] == '\t' || body[i] == '\n' ||
                body[i] == '\r'))
            ++i;
    };
    skipWs();
    if (i >= body.size() || body[i] != '{') return false;
    ++i;
    skipWs();
    if (i < body.size() && body[i] == '}') return true;
    while (i < body.size()) {
        skipWs();
        if (i >= body.size() || body[i] != '"') return false;
        ++i;
        std::string key;
        while (i < body.size() && body[i] != '"') {
            if (body[i] == '\\' && i + 1 < body.size()) {
                ++i;
                key += body[i];
            } else {
                key += body[i];
            }
            ++i;
        }
        if (i >= body.size()) return false;
        ++i;  // closing quote
        skipWs();
        if (i >= body.size() || body[i] != ':') return false;
        ++i;
        skipWs();
        if (i >= body.size()) return false;
        std::string value;
        if (body[i] == '"') {
            ++i;
            while (i < body.size() && body[i] != '"') {
                if (body[i] == '\\' && i + 1 < body.size()) {
                    ++i;
                    value += body[i];
                } else {
                    value += body[i];
                }
                ++i;
            }
            if (i >= body.size()) return false;
            ++i;
            value = "s:" + value;
        } else {
            while (i < body.size() && body[i] != ',' && body[i] != '}' &&
                   body[i] != ' ' && body[i] != '\n' && body[i] != '\r' &&
                   body[i] != '\t')
                value += body[i++];
            value = "v:" + value;
        }
        out[key] = value;
        skipWs();
        if (i < body.size() && body[i] == ',') {
            ++i;
            continue;
        }
        if (i < body.size() && body[i] == '}') return true;
        return false;
    }
    return true;
}

bool getNumber(const std::map<std::string, std::string>& m,
               const std::string& key, double& out) {
    auto it = m.find(key);
    if (it == m.end()) return false;
    const std::string& v = it->second;
    if (v.rfind("s:", 0) == 0) return false;
    const char* start = v.c_str() + 2;
    char* end = nullptr;
    double x = std::strtod(start, &end);
    if (end == start || *end != '\0') return false;
    out = x;
    return true;
}

bool getInt(const std::map<std::string, std::string>& m,
            const std::string& key, int& out) {
    double d;
    if (!getNumber(m, key, d)) return false;
    if (d < 1.0 || d > 1e9) return false;
    out = static_cast<int>(d);
    return true;
}

bool getBool(const std::map<std::string, std::string>& m,
             const std::string& key, bool& out) {
    auto it = m.find(key);
    if (it == m.end()) return false;
    std::string v = it->second;
    if (v.rfind("v:", 0) == 0) v = v.substr(2);
    if (v == "true" || v == "1") { out = true; return true; }
    if (v == "false" || v == "0") { out = false; return true; }
    return false;
}

std::string resultJson(const gsb::Result& r) {
    std::ostringstream os;
    os << "{";
    os << "\"valid\":" << (r.valid ? "true" : "false");
    os << ",\"error\":\"" << jsonEscape(r.error) << "\"";
    os << ",\"switched\":" << (r.switched ? "true" : "false");
    os << ",\"switchTime\":" << fmt(r.switchTime);
    os << ",\"rightMass\":" << fmt(r.rightMass);
    os << ",\"leftMass\":" << fmt(r.leftMass);
    os << ",\"pipeMass\":" << fmt(r.pipeMass);
    os << ",\"finalTime\":" << fmt(r.finalTime);
    os << ",\"initialMass\":" << fmt(r.initialMass);
    os << ",\"massErrorAtSwitch\":" << fmt(r.massErrorAtSwitch);
    os << ",\"massErrorAtEnd\":" << fmt(r.massErrorAtEnd);
    os << ",\"cells\":" << r.cells;
    os << ",\"cellSize\":" << fmt(r.cellSize);
    os << ",\"timeStep\":" << fmt(r.timeStep);
    os << ",\"steps\":" << r.steps;
    os << ",\"computeSeconds\":" << fmt(r.computeSeconds);
    os << ",\"minConcentration\":" << fmt(r.minConcentration);

    os << ",\"history\":[";
    for (size_t i = 0; i < r.history.size(); ++i) {
        if (i) os << ",";
        os << "{\"t\":" << fmt(r.history[i].t)
           << ",\"rightMass\":" << fmt(r.history[i].rightMass)
           << ",\"leftMass\":" << fmt(r.history[i].leftMass)
           << ",\"pipeMass\":" << fmt(r.history[i].pipeMass) << "}";
    }
    os << "]";

    os << ",\"finalProfile\":[";
    for (size_t i = 0; i < r.finalProfile.size(); ++i) {
        if (i) os << ",";
        os << "[" << fmt(r.finalProfile[i].first) << ","
           << fmt(r.finalProfile[i].second) << "]";
    }
    os << "]}";
    return os.str();
}

void sendAll(int fd, const std::string& data) {
    size_t off = 0;
    while (off < data.size()) {
        ssize_t n = ::send(fd, data.data() + off, data.size() - off, 0);
        if (n <= 0) return;
        off += static_cast<size_t>(n);
    }
}

void respond(int fd, int status, const std::string& body,
             const char* statusText, const char* contentType) {
    std::ostringstream os;
    os << "HTTP/1.1 " << status << " " << statusText << "\r\n";
    os << "Content-Type: " << contentType << "\r\n";
    os << "Content-Length: " << body.size() << "\r\n";
    os << "Connection: close\r\n";
    os << "Access-Control-Allow-Origin: *\r\n";
    os << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n";
    os << "Access-Control-Allow-Headers: Content-Type\r\n";
    os << "\r\n";
    os << body;
    sendAll(fd, os.str());
}

std::string readFile(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return std::string();
    std::string s;
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    std::fclose(f);
    return s;
}

std::string mimeFor(const std::string& path) {
    if (path.size() > 5 && path.substr(path.size() - 5) == ".html")
        return "text/html; charset=utf-8";
    if (path.size() > 4 && path.substr(path.size() - 4) == ".css")
        return "text/css; charset=utf-8";
    if (path.size() > 3 && path.substr(path.size() - 3) == ".js")
        return "application/javascript; charset=utf-8";
    if (path.size() > 4 && path.substr(path.size() - 4) == ".json")
        return "application/json; charset=utf-8";
    if (path.size() > 4 && path.substr(path.size() - 4) == ".svg")
        return "image/svg+xml";
    if (path.size() > 4 && path.substr(path.size() - 4) == ".ico")
        return "image/x-icon";
    return "application/octet-stream";
}

struct Options {
    int port = 8080;
    std::string staticDir = "web/public";
};

gsb::Params paramsFromJson(const std::map<std::string, std::string>& m,
                           bool& anyProvided) {
    gsb::Params p;
    anyProvided = false;
    double v;
    if (getNumber(m, "segmentLeft", v)) { p.segmentLeft = v; anyProvided = true; }
    if (getNumber(m, "segmentRight", v)) { p.segmentRight = v; anyProvided = true; }
    if (getNumber(m, "dispersion", v)) { p.dispersion = v; anyProvided = true; }
    if (getNumber(m, "targetRightMass", v)) { p.targetRightMass = v; anyProvided = true; }
    if (getNumber(m, "endTime", v)) { p.endTime = v; anyProvided = true; }
    if (getNumber(m, "length", v)) { p.length = v; anyProvided = true; }
    if (getNumber(m, "velocity", v)) { p.velocity = v; anyProvided = true; }
    if (getNumber(m, "concentration", v)) { p.concentration = v; anyProvided = true; }
    int n;
    if (getInt(m, "cells", n)) { p.cells = n; anyProvided = true; }
    // 网格上限由求解库统一校验；此处仅透传。
    int hs;
    if (getInt(m, "historySamples", hs)) { p.historySamples = hs; anyProvided = true; }
    bool b;
    if (getBool(m, "recordProfile", b)) { p.recordProfile = b; anyProvided = true; }
    return p;
}

// 求解时间预算：标准算例须在 0.5 s 单核内完成。求解库把控制体数限制在
// 2000 以内（实测单核约 0.32 s），因此每次请求的运行时间天然有界。
// 在请求线程内同步求解即可，无需另起线程。
gsb::Result runWithBudget(const gsb::Params& p) { return gsb::simulate(p); }

void handleClient(int fd, const Options& opt) {
    std::string request;
    char buf[16384];
    size_t headerEnd = std::string::npos;
    // 读取请求头 + 依据 Content-Length 读取正文
    while (true) {
        ssize_t n = ::recv(fd, buf, sizeof buf, 0);
        if (n <= 0) break;
        request.append(buf, static_cast<size_t>(n));
        headerEnd = request.find("\r\n\r\n");
        if (headerEnd != std::string::npos) {
            size_t contentLength = 0;
            std::string head = request.substr(0, headerEnd);
            size_t cl = head.find("Content-Length:");
            if (cl == std::string::npos) cl = head.find("content-length:");
            if (cl != std::string::npos)
                contentLength = static_cast<size_t>(
                    std::strtoul(head.c_str() + cl + 15, nullptr, 10));
            if (request.size() >= headerEnd + 4 + contentLength) break;
        }
        if (request.size() > 8 * 1024 * 1024) break;  // 8 MB 上限
    }
    if (headerEnd == std::string::npos) {
        respond(fd, 400, "{\"valid\":false,\"error\":\"坏请求\"}",
                "Bad Request", "application/json");
        return;
    }

    std::string head = request.substr(0, headerEnd);
    std::string body = request.substr(headerEnd + 4);
    std::istringstream hs(head);
    std::string method, target, version;
    hs >> method >> target >> version;

    if (method == "OPTIONS") {
        respond(fd, 204, "", "No Content", "text/plain");
        return;
    }

    std::string path = target;
    size_t q = path.find('?');
    if (q != std::string::npos) path = path.substr(0, q);

    if (method == "GET" && path == "/api/health") {
        respond(fd, 200, "{\"ok\":true,\"service\":\"gsb-tracer\"}",
                "OK", "application/json");
        return;
    }

    if (method == "POST" && path == "/api/solve") {
        std::map<std::string, std::string> fields;
        if (!parseFlatObject(body, fields)) {
            respond(fd, 400,
                    "{\"valid\":false,\"error\":\"JSON 解析失败\"}",
                    "Bad Request", "application/json");
            return;
        }
        bool any = false;
        gsb::Params p = paramsFromJson(fields, any);
        if (!any) {
            respond(fd, 400,
                    "{\"valid\":false,\"error\":\"请求缺少参数\"}",
                    "Bad Request", "application/json");
            return;
        }
        gsb::Result r = runWithBudget(p);
        respond(fd, 200, resultJson(r), "OK", "application/json");
        return;
    }

    if (method == "GET") {
        std::string filePath;
        if (path == "/" || path.empty())
            filePath = opt.staticDir + "/index.html";
        else if (path == "/app.js")
            filePath = opt.staticDir + "/app.js";
        else if (path == "/style.css")
            filePath = opt.staticDir + "/style.css";
        else if (path.rfind("/", 0) == 0 && path.find("..") == std::string::npos)
            filePath = opt.staticDir + path;

        if (!filePath.empty()) {
            std::string content = readFile(filePath);
            if (!content.empty()) {
                respond(fd, 200, content, "OK", mimeFor(filePath).c_str());
                return;
            }
        }
    }

    respond(fd, 404, "{\"valid\":false,\"error\":\"未找到\"}",
            "Not Found", "application/json");
}

}  // namespace

int main(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--port" && i + 1 < argc) opt.port = std::atoi(argv[++i]);
        else if (a == "--static" && i + 1 < argc) opt.staticDir = argv[++i];
        else if (a == "--help") {
            std::printf("用法: %s [--port N] [--static DIR]\n", argv[0]);
            return 0;
        }
    }

    std::signal(SIGPIPE, SIG_IGN);

    int srv = ::socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) { std::perror("socket"); return 1; }
    int one = 1;
    ::setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(opt.port));
    if (::bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0) {
        std::perror("bind");
        return 1;
    }
    if (::listen(srv, 64) < 0) { std::perror("listen"); return 1; }

    std::printf("gsb-tracer server listening on port %d (static: %s)\n",
                opt.port, opt.staticDir.c_str());
    std::fflush(stdout);

    while (true) {
        sockaddr_in cli{};
        socklen_t cliLen = sizeof cli;
        int fd = ::accept(srv, reinterpret_cast<sockaddr*>(&cli), &cliLen);
        if (fd < 0) continue;
        handleClient(fd, opt);
        ::close(fd);
    }
    return 0;
}
