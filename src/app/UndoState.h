#pragma once
// Undo / redo snapshots and the serialisation shared with scene files.

// Undo / redo
// Every frame the editable state (transforms, visibility, materials, look, physics settings,
// snapshots, colliders, saved cameras) is written into a small byte buffer - a few KB. When it
// differs from the last one and no mouse button / widget is held, the old buffer goes on the
// undo stack. A whole slider drag is therefore one step. Snapshot poses are shared pointers,
// never copied. 200 steps of a typical scene is well under 2 MB.
struct Archive {
    bool load = false;
    std::vector<uint8_t>* buf = nullptr;
    std::vector<std::shared_ptr<const App::SnapData>>* refs = nullptr;
    size_t pos = 0, refPos = 0;
    void raw(void* p, size_t n) {
        if (load) { if (pos + n <= buf->size() && n) std::memcpy(p, buf->data() + pos, n); pos += n; }
        else { const uint8_t* b = (const uint8_t*)p; buf->insert(buf->end(), b, b + n); }
    }
    template <class T> void pod(T& v) { static_assert(std::is_trivially_copyable<T>::value, "pod"); raw(&v, sizeof(T)); }
    void str(std::string& s) { uint32_t n = (uint32_t)s.size(); pod(n); if (load) s.resize(n); if (n) raw(&s[0], n); }
    template <class T, class F> void vec(std::vector<T>& v, F f) { uint32_t n = (uint32_t)v.size(); pod(n); if (load) v.resize(n); for (T& e : v) f(e); }
    void ref(std::shared_ptr<const App::SnapData>& p) {
        uint64_t id = (uint64_t)(uintptr_t)p.get();
        pod(id);
        if (load) p = refPos < refs->size() ? (*refs)[refPos++] : nullptr;
        else refs->push_back(p);
    }
};
struct Archive;

void visitMaterial(Archive& ar, Material& m);
void saveState(App& app, App::UndoEntry& e);
void restoreState(App& app, App::UndoEntry& e);
void undoTrack(App& app);
void showToast(App& app, const std::string& text);
void pushGeoUndo(App& app, int mi, const char* label);
void undo(App& app);
void redo(App& app);
