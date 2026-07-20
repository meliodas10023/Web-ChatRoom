/**
 * chat_page.h - 静态文件服务
 *
 * 从 web/ 目录读取前端文件并返回 HTTP 响应。
 * 文件结构：
 *   web/
 *     index.html   ← 主页面
 *     style.css    ← 样式表
 *     app.js       ← JavaScript 逻辑
 *
 * 提供两个函数：
 *   - read_web_file(filename)    : 读取 web/ 目录下的文件内容
 *   - serve_static(path, type)   : 构建静态文件的 HTTP 响应
 */
#pragma once

#include "http_server.h"
#include <fstream>
#include <sstream>
#include <string>

// 读取 web/ 目录下的文件，返回文件内容字符串
// 文件路径相对于程序运行目录
inline std::string read_web_file(const std::string& filename) {
    std::ifstream file("web/" + filename, std::ios::binary);
    if (!file.is_open()) return "";
    std::ostringstream oss;
    oss << file.rdbuf();
    return oss.str();
}

// 根据文件扩展名返回 Content-Type
inline std::string mime_type(const std::string& path) {
    if (path.size() >= 4 && path.compare(path.size()-4, 4, ".css") == 0)
        return "text/css; charset=utf-8";
    if (path.size() >= 3 && path.compare(path.size()-3, 3, ".js") == 0)
        return "application/javascript; charset=utf-8";
    if (path.size() >= 5 && path.compare(path.size()-5, 5, ".html") == 0)
        return "text/html; charset=utf-8";
    if (path.size() >= 4 && path.compare(path.size()-4, 4, ".svg") == 0)
        return "image/svg+xml";
    if (path.size() >= 4 && path.compare(path.size()-4, 4, ".png") == 0)
        return "image/png";
    if (path.size() >= 4 && path.compare(path.size()-4, 4, ".jpg") == 0)
        return "image/jpeg";
    return "application/octet-stream";
}

// 构建静态文件的 HTTP 响应
// path: 请求路径，如 "/style.css" → 读取 web/style.css
inline HttpResponse serve_static(const std::string& path) {
    // 去掉开头的 '/'，得到文件名
    std::string filename = path.size() > 0 ? path.substr(1) : "index.html";
    if (filename.empty()) filename = "index.html";

    std::string content = read_web_file(filename);
    if (content.empty()) {
        return HttpResponse::error(404, "Not Found");
    }

    return HttpResponse::ok(content, mime_type(filename));
}
