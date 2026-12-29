#pragma once
#include <cctype>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

struct HttpResponse {
    int status = 0;
    std::vector<std::pair<std::string, std::string>> headers; // Names are lower case.
    std::string body;
    // False when the connection ended before the whole body arrived.
    bool complete = false;
};

// Returns false for malformed or unterminated chunked data.
inline bool decodeChunkedBody(const std::string& raw, std::string& out) {
    out.clear();
    size_t pos = 0;
    while (true) {
        const size_t lineEnd = raw.find("\r\n", pos);
        if (lineEnd == std::string::npos || lineEnd == pos ||
            !std::isxdigit(static_cast<unsigned char>(raw[pos]))) return false;
        const size_t length = std::strtoull(raw.c_str() + pos, nullptr, 16);
        pos = lineEnd + 2;
        if (length == 0) return true;
        if (length > raw.size() - pos || raw.size() - pos - length < 2) return false;
        out.append(raw, pos, length);
        pos += length;
        if (raw.compare(pos, 2, "\r\n") != 0) return false;
        pos += 2;
    }
}

// Returns false until the status line and all headers have arrived.
inline bool parseHttpResponse(const std::string& raw, bool peerClosed, HttpResponse& out) {
    out = {};
    const size_t headerEnd = raw.find("\r\n\r\n");
    if (headerEnd == std::string::npos || raw.compare(0, 5, "HTTP/") != 0) return false;
    const size_t space = raw.find(' ');
    if (space == std::string::npos || space + 4 > headerEnd) return false;
    for (size_t i = space + 1; i < space + 4; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(raw[i]))) return false;
        out.status = out.status * 10 + (raw[i] - '0');
    }

    bool chunked = false;
    bool hasLength = false;
    size_t length = 0;
    for (size_t pos = raw.find("\r\n") + 2; pos < headerEnd;) {
        const size_t end = raw.find("\r\n", pos);
        const size_t colon = raw.find(':', pos);
        if (colon != std::string::npos && colon < end) {
            std::string name = raw.substr(pos, colon - pos);
            for (char& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            size_t first = colon + 1;
            while (first < end && (raw[first] == ' ' || raw[first] == '\t')) ++first;
            std::string value = raw.substr(first, end - first);
            if (name == "transfer-encoding") {
                std::string lower = value;
                for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                chunked = lower.find("chunked") != std::string::npos;
            } else if (name == "content-length" && !value.empty() && std::isdigit(static_cast<unsigned char>(value[0]))) {
                hasLength = true;
                length = std::strtoull(value.c_str(), nullptr, 10);
            }
            out.headers.emplace_back(std::move(name), std::move(value));
        }
        pos = end + 2;
    }

    const std::string body = raw.substr(headerEnd + 4);
    if (out.status == 204 || out.status == 304) {
        out.complete = true;
    } else if (chunked) {
        out.complete = decodeChunkedBody(body, out.body);
    } else if (hasLength) {
        out.complete = body.size() >= length;
        out.body = body.substr(0, length);
    } else {
        out.complete = peerClosed;
        out.body = body;
    }
    return true;
}
