// The retained-primitive list (gen3_retained.hpp). Deterministic.
#include "mfd/gen3_retained.hpp"
#include <cassert>
#include <iostream>
#include <string>

using namespace mfd::gen3;

namespace {
struct Key {
    char kind = 't';     // 't' text, 'i' icon
    std::string text;
    int colour = 0;
    bool operator==(const Key &o) const { return kind == o.kind && text == o.text && colour == o.colour; }
    bool updatable(const Key &w) const { return kind == 't' && w.kind == 't'; }  // a label changes in place
};
using List = RetainedList<Key, int>;

Key t(const char *s, int c = 0) { return {'t', s, c}; }
Key icon(const char *s) { return {'i', s, 0}; }

// Run one render of `keys`; handles are numbered from `next_id`. Returns the number of objects created.
int render(List &l, const std::vector<Key> &keys, int &next_id, std::vector<int> &deleted, int *updates = nullptr) {
    int created = 0;
    l.begin();
    for (const auto &k : keys) {
        const auto d = l.next(k);
        if (d.step == RetainedStep::Update && updates) ++*updates;
        if (d.step == RetainedStep::Rebuild) {
            for (int h : d.dropped) deleted.push_back(h);
            l.attach(next_id++);
            ++created;
        }
    }
    for (int h : l.finish()) deleted.push_back(h);
    return created;
}

void test_first_render_and_reuse() {
    List l;
    int id = 1;
    std::vector<int> deleted;
    assert(render(l, {t("a"), icon("x"), t("b")}, id, deleted) == 3 && l.size() == 3);
    assert(render(l, {t("a"), icon("x"), t("b")}, id, deleted) == 0 && deleted.empty());  // nothing changed: nothing made
}

void test_in_place_update() {
    List l;
    int id = 1, updates = 0;
    std::vector<int> deleted;
    render(l, {t("a"), icon("x"), t("b")}, id, deleted);
    assert(render(l, {t("a2"), icon("x"), t("b", 5)}, id, deleted, &updates) == 0 && updates == 2 && deleted.empty());
}

void test_rebuild_drops_the_tail_in_order() {
    List l;
    int id = 1;
    std::vector<int> deleted;
    render(l, {t("a"), icon("x"), t("b"), t("c")}, id, deleted);  // handles 1..4
    // The icon changes: it and everything after it are rebuilt, so the z-order stays the face's order.
    assert(render(l, {t("a"), icon("y"), t("b"), t("c")}, id, deleted) == 3);
    assert((deleted == std::vector<int>{2, 3, 4}));
    assert(l.first() == 1);  // the untouched prefix keeps its object
}

void test_shorter_render_deletes_the_rest() {
    List l;
    int id = 1;
    std::vector<int> deleted;
    render(l, {t("a"), t("b"), t("c")}, id, deleted);
    assert(render(l, {t("a")}, id, deleted) == 0);
    assert((deleted == std::vector<int>{2, 3}) && l.size() == 1);
}

void test_longer_render_appends() {
    List l;
    int id = 1;
    std::vector<int> deleted;
    render(l, {t("a")}, id, deleted);
    assert(render(l, {t("a"), t("b")}, id, deleted) == 1 && deleted.empty() && l.size() == 2);
}

void test_reset() {
    List l;
    int id = 1;
    std::vector<int> deleted;
    render(l, {t("a"), t("b")}, id, deleted);
    l.reset();
    assert(l.size() == 0 && render(l, {t("a"), t("b")}, id, deleted) == 2 && deleted.empty());
}
} // namespace

int main() {
    test_first_render_and_reuse();
    test_in_place_update();
    test_rebuild_drops_the_tail_in_order();
    test_shorter_render_deletes_the_rest();
    test_longer_render_appends();
    test_reset();
    std::cout << "Gen3 retained list assertions passed\n";
}
