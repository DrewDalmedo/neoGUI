// Font lookup through DirectWrite, which is part of Windows. DirectWrite's
// headers are C++ only, so this one file is C++; it exposes the C functions
// declared in fontlocate.h and nothing else.
#include <windows.h> // all of it: MinGW's DirectWrite headers need the RPC parts
#include <dwrite_2.h>

#include <stdlib.h>
#include <string.h>

extern "C" {
#include "fontlocate.h"
}

#ifdef _MSC_VER
#pragma comment(lib, "dwrite.lib")
#endif

namespace {

template <typename T> void release(T *&p)
{
    if (p) {
        p->Release();
        p = nullptr;
    }
}

IDWriteFactory2 *factory;
IDWriteFontCollection *collection;
IDWriteFontFallback *fallback;
bool tried;

bool init()
{
    if (tried) {
        return factory != nullptr;
    }
    tried = true;
    HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2),
                                     reinterpret_cast<IUnknown **>(&factory));
    if (FAILED(hr)) {
        factory = nullptr;
        return false;
    }
    if (FAILED(factory->GetSystemFontCollection(&collection, FALSE))) {
        release(factory);
        return false;
    }
    if (FAILED(factory->GetSystemFontFallback(&fallback))) {
        fallback = nullptr;
    }
    return true;
}

wchar_t *to_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 0) {
        return nullptr;
    }
    wchar_t *w = static_cast<wchar_t *>(malloc(sizeof(wchar_t) * (size_t)n));
    if (w && MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) <= 0) {
        free(w);
        return nullptr;
    }
    return w;
}

char *to_utf8(const wchar_t *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) {
        return nullptr;
    }
    char *s = static_cast<char *>(malloc((size_t)n));
    if (s && WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, nullptr, nullptr) <= 0) {
        free(s);
        return nullptr;
    }
    return s;
}

// The file and face index of a font, if it is a local file.
bool locate(IDWriteFont *font, FontLocation *out)
{
    IDWriteFontFace *face = nullptr;
    if (FAILED(font->CreateFontFace(&face))) {
        return false;
    }
    bool ok = false;
    UINT32 nfiles = 0;
    if (SUCCEEDED(face->GetFiles(&nfiles, nullptr)) && nfiles >= 1) {
        IDWriteFontFile *files[4] = {};
        UINT32 n = nfiles > 4 ? 4 : nfiles;
        if (nfiles <= 4 && SUCCEEDED(face->GetFiles(&n, files))) {
            const void *key = nullptr;
            UINT32 keysize = 0;
            IDWriteFontFileLoader *loader = nullptr;
            IDWriteLocalFontFileLoader *local = nullptr;
            if (SUCCEEDED(files[0]->GetReferenceKey(&key, &keysize)) &&
                SUCCEEDED(files[0]->GetLoader(&loader)) &&
                SUCCEEDED(loader->QueryInterface(__uuidof(IDWriteLocalFontFileLoader),
                                                 reinterpret_cast<void **>(&local)))) {
                UINT32 len = 0;
                if (SUCCEEDED(local->GetFilePathLengthFromKey(key, keysize, &len))) {
                    wchar_t *path = static_cast<wchar_t *>(malloc(sizeof(wchar_t) * (len + 1)));
                    if (path && SUCCEEDED(local->GetFilePathFromKey(key, keysize, path, len + 1))) {
                        out->path = to_utf8(path);
                        out->index = (long)face->GetIndex();
                        ok = out->path != nullptr;
                    }
                    free(path);
                }
            }
            release(local);
            release(loader);
            for (UINT32 i = 0; i < n; ++i) {
                release(files[i]);
            }
        }
    }
    release(face);
    return ok;
}

// The text DirectWrite's fallback is asked about: one character.
class OneChar : public IDWriteTextAnalysisSource {
  public:
    OneChar(const wchar_t *text, UINT32 len) : text_(text), len_(len) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **obj) override
    {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextAnalysisSource)) {
            *obj = this;
            AddRef();
            return S_OK;
        }
        *obj = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs_; }

    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 pos, const WCHAR **text, UINT32 *len) override
    {
        if (pos >= len_) {
            *text = nullptr;
            *len = 0;
        } else {
            *text = text_ + pos;
            *len = len_ - pos;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 pos, const WCHAR **text, UINT32 *len) override
    {
        if (pos == 0 || pos > len_) {
            *text = nullptr;
            *len = 0;
        } else {
            *text = text_;
            *len = pos;
        }
        return S_OK;
    }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override
    {
        return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
    }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32, UINT32 *len, const WCHAR **locale) override
    {
        *locale = L"";
        *len = len_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32, UINT32 *len,
                                                    IDWriteNumberSubstitution **sub) override
    {
        *sub = nullptr;
        *len = len_;
        return S_OK;
    }

  private:
    const wchar_t *text_;
    UINT32 len_;
    ULONG refs_ = 1;
};

} // namespace

extern "C" bool fontlocate_os_find(const char *family, bool bold, bool italic, FontLocation *out)
{
    if (!init()) {
        return false;
    }
    wchar_t *name = to_wide(family);
    if (!name) {
        return false;
    }
    UINT32 index = 0;
    BOOL exists = FALSE;
    HRESULT hr = collection->FindFamilyName(name, &index, &exists);
    free(name);
    if (FAILED(hr) || !exists) {
        return false;
    }
    IDWriteFontFamily *fam = nullptr;
    IDWriteFont *font = nullptr;
    bool ok = false;
    if (SUCCEEDED(collection->GetFontFamily(index, &fam)) &&
        SUCCEEDED(fam->GetFirstMatchingFont(bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                            DWRITE_FONT_STRETCH_NORMAL,
                                            italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                            &font))) {
        ok = locate(font, out);
    }
    release(font);
    release(fam);
    return ok;
}

// DirectWrite's own fallback already gives Segoe UI Emoji, a COLR font
// FreeType draws in colour, for emoji, and text fonts for the rest, so the
// colour preference is left to it.
extern "C" bool fontlocate_os_fallback(uint32_t cp, bool bold, bool italic, bool color,
                                       FontLocation *out)
{
    (void)color;
    if (!init() || !fallback) {
        return false;
    }
    wchar_t text[3];
    UINT32 len;
    if (cp >= 0x10000) {
        cp -= 0x10000;
        text[0] = (wchar_t)(0xD800 + (cp >> 10));
        text[1] = (wchar_t)(0xDC00 + (cp & 0x3FF));
        len = 2;
    } else {
        text[0] = (wchar_t)cp;
        len = 1;
    }
    text[len] = 0;
    OneChar source(text, len);
    UINT32 mapped = 0;
    IDWriteFont *font = nullptr;
    FLOAT scale = 1.0f;
    HRESULT hr = fallback->MapCharacters(&source, 0, len, collection, nullptr,
                                         bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                         italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, &mapped, &font, &scale);
    bool ok = SUCCEEDED(hr) && font && mapped > 0 && locate(font, out);
    release(font);
    return ok;
}

extern "C" void fontlocate_os_shutdown(void)
{
    release(fallback);
    release(collection);
    release(factory);
    tried = false;
}
