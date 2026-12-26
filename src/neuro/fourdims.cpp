#include "fourdims.h"
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace neuro {
namespace {
// Запись protobuf: номер поля, вид и содержимое. all — вместе с заголовком
struct Field { int number = 0, kind = 0; std::string_view body, all; };
std::uint64_t number(std::string_view &s) {
    std::uint64_t r = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (s.empty()) break;
        const auto b = std::uint8_t(s.front());
        s.remove_prefix(1);
        r |= std::uint64_t(b & 127) << shift;
        if (!(b & 128)) return r;
    }
    throw std::runtime_error("файл нейросети оборван");
}
std::vector<Field> fields(std::string_view s) {
    std::vector<Field> r;
    while (!s.empty()) {
        const std::string_view from = s;
        const std::uint64_t tag = number(s);
        Field f{int(tag >> 3), int(tag & 7), {}, {}};
        std::uint64_t n = 0;
        if (f.kind == 0) number(s);
        else if (f.kind == 1) n = 8;
        else if (f.kind == 5) n = 4;
        else if (f.kind == 2) n = number(s);
        else throw std::runtime_error("файл нейросети непонятен");
        if (n > s.size()) throw std::runtime_error("файл нейросети оборван");
        f.body = s.substr(0, std::size_t(n));
        s.remove_prefix(std::size_t(n));
        f.all = from.substr(0, from.size() - s.size());
        r.push_back(f);
    }
    return r;
}
void put(std::string &to, std::uint64_t v) { for (; v > 127; v >>= 7) to += char(v & 127 | 128); to += char(v); }
void put(std::string &to, int field, std::string_view body) { put(to, std::uint64_t(field) << 3 | 2); put(to, body.size()); to += body; }
void put(std::string &to, int field, std::uint64_t v) { put(to, std::uint64_t(field) << 3); put(to, v); }

struct Node { std::vector<std::string> in, out; std::string name, op; };
Node read(std::string_view s) {
    Node n;
    for (const Field &f : fields(s)) {
        if (f.number == 1) n.in.emplace_back(f.body);
        else if (f.number == 2) n.out.emplace_back(f.body);
        else if (f.number == 3) n.name = f.body;
        else if (f.number == 4) n.op = f.body;
    }
    return n;
}
std::string node(const char *op, const std::vector<std::string> &in, const std::string &out, const std::string &attribute = {}) {
    std::string n, r;
    for (const std::string &x : in) put(n, 1, std::string_view(x));
    put(n, 2, std::string_view(out));
    put(n, 3, std::string_view(out + "/" + op));
    put(n, 4, std::string_view(op));
    if (!attribute.empty()) put(n, 5, std::string_view(attribute));
    put(r, 1, std::string_view(n));
    return r;
}
}  // namespace

int fourDims(std::string &model) {
    constexpr int kGraph = 7, kNode = 1, kTable = 5;
    const char *const kLast = "las_last";
    const auto top = fields(model);
    std::string graph;
    int done = 0;
    for (const Field &g : top) {
        if (g.number != kGraph) continue;
        const auto all = fields(g.body);
        std::set<std::string> grown;                       // к чему последней добавили единицу
        for (const Field &f : all) if (f.number == kNode) if (const Node n = read(f.body); n.op == "Unsqueeze" && !n.out.empty()) grown.insert(n.out[0]);
        graph.reserve(g.body.size() + (std::size_t(1) << 17));
        for (const Field &f : all) {
            if (f.number == kNode) if (const Node n = read(f.body); n.op == "MatMul" && n.in.size() == 2 && n.out.size() == 1 && grown.contains(n.in[1])) {
                const std::string own = "las_mm" + std::to_string(done++);
                std::string perm;                          // AttributeProto: имя, числа, вид INTS
                put(perm, 1, std::string_view("perm"));
                put(perm, 8, std::uint64_t(1));
                put(perm, 8, std::uint64_t(0));
                put(perm, 20, std::uint64_t(7));
                graph += node("Squeeze", {n.in[1], kLast}, own + "b");
                graph += node("Transpose", {n.in[0]}, own + "a", perm);
                graph += node("MatMul", {own + "b", own + "a"}, own + "m");
                graph += node("Unsqueeze", {own + "m", kLast}, n.out[0]);
                continue;
            }
            graph += f.all;
        }
        if (!done) return 0;
        std::string last;                                  // TensorProto: одно число −1
        put(last, 1, std::uint64_t(1));
        put(last, 2, std::uint64_t(7));
        put(last, 7, ~std::uint64_t(0));
        put(last, 8, std::string_view(kLast));
        put(graph, kTable, std::string_view(last));
    }
    if (!done) return 0;
    std::string out;
    out.reserve(graph.size() + 4096);
    for (const Field &f : top) if (f.number == kGraph) put(out, kGraph, std::string_view(graph)); else out += f.all;
    model = std::move(out);
    return done;
}

bool manyPrints(std::string &model) {
    // Описание входа в файле: имя, за ним стороны. Новое имя той же длины — остальное не сдвигается
    const std::string input = std::string("\x0a\x07") + "weights", side = std::string("\x12\x05") + "batch";
    const std::size_t at = model.rfind(input);
    if (at == std::string::npos) return false;
    const std::size_t to = model.find(side, at);
    if (to == std::string::npos || to - at > 40) return false;
    model.replace(to + 2, 5, "voice");
    return true;
}

}  // namespace neuro
