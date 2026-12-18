#include "Injector.h"

#include "Decima/Core/ExportedSymbolGroup.h"
#include "Decima/Core/StreamingManager.h"
#include "Decima/Core/LocalizedTextResource.h"
#include "Decima/Core/RTTI.h"
#include "Decima/PCore/Ref.h"
#include "Util/Offsets.h"

#include <Windows.h>
#include <detours.h>
#include <nlohmann/json.hpp>

#include <array>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <string_view>
#include <unordered_map>

static void (*RTTIFactory_RegistersSymbols)(void *);

static void RTTIFactory_RegistersSymbols_Hook(void *inUnk) {
    RTTIFactory_RegistersSymbols(inUnk);

    static auto registered = []() {
        auto offset = Offsets::GetModule().first;

        for (auto &[symbol, hash]: ExportedSymbols::Get().mAllSymbols) {
            if (symbol->mKind == ExportedSymbol::Kind::Function) {
                Offsets::MapAddress(symbol->mName, reinterpret_cast<uintptr_t>(symbol->mLanguage[0].mAddress) - offset);
            }
        }
        return true;
    }();
}

static void *gMemAlloc(size_t inSize) {
    using MallocFn = void *(*)(size_t inSize);
    return Offsets::CallID<"gExportedMemAlloc", MallocFn>(inSize);
}

static void gMemFree(void *inPtr) {
    using FreeFn = void (*)(void *inPtr);
    return Offsets::CallID<"gExportedMemFree", FreeFn>(inPtr);
}

// Pure Win32 logger (avoids STL crashes without an attached console)
static void SubLog(const char *fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf, sizeof(buf) - 2, fmt, args);
    va_end(args);
    if (n <= 0)
        return;

    size_t len = static_cast<size_t>(n);
    if (len >= sizeof(buf) - 2)
        len = sizeof(buf) - 2;
    buf[len++] = '\r';
    buf[len++] = '\n';

    HANDLE hFile = CreateFileA(
        "fwl_subtitles.log",
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hFile, buf, static_cast<DWORD>(len), &written, nullptr);
        CloseHandle(hFile);
    }
}

// ============================================================================
// Embedded Vietnamese recap subtitles for [65405:1] SubtitlesResource
// ObjectUUID: 51d49d73-50b2-934f-b1ed-3f545a2268b0
// English track has 50 events = 25 pairs (ShowInCensoredRegion: false/true)
// Pure ASCII \uXXXX escapes so MSVC compiles exact UTF-16LE on any codepage.
// ============================================================================
static const GGUUID kRecapSubtitlesUUID = GGUUID::Parse("51d49d73-50b2-934f-b1ed-3f545a2268b0");

static constexpr std::array<const wchar_t *, 25> kRecapVietnamese = {
    L"Sylens: Su\u1ed1t c\u1ea3 \u0111\u1eddi theo \u0111u\u1ed5i tri th\u1ee9c, m\u1ed9t c\u00e2u h\u1ecfi lu\u00f4n \u00e1m \u1ea3nh t\u00f4i:",
    L"Sylens: Th\u1ebf gi\u1edbi c\u1ee7a ch\u00fang ta h\u00ecnh th\u00e0nh nh\u01b0 th\u1ebf n\u00e0o?",
    L"Sylens: C\u00e1c C\u1ed5 Nh\u00e2n \u0111\u00e3 di\u1ec7t vong t\u1eeb\nngh\u00ecn n\u0103m tr\u01b0\u1edbc...",
    L"Sylens: ...k\u00edch ho\u1ea1t s\u1ef1 tuy\u1ec7t ch\u1ee7ng c\u1ee7a to\u00e0n b\u1ed9 s\u1ef1 s\u1ed1ng.",
    L"Sylens: C\u00f4 \u1ea5y \u0111\u00e3 cho t\u00f4i th\u1ea5y c\u00e1ch m\u1ecdi th\u1ee9 \u0111\u01b0\u1ee3c t\u00e1i sinh.",
    L"Sylens: M\u1ed9t c\u00f4 b\u00e9 b\u1ecb ru\u1ed3ng b\u1ecf,\nkh\u00f4ng bi\u1ebft g\u00ec v\u1ec1 t\u1ea7m quan tr\u1ecdng c\u1ee7a ch\u00ednh m\u00ecnh.",
    L"Sylens: Qua c\u00f4 \u1ea5y, t\u00f4i hi\u1ec3u r\u1eb1ng s\u1ef1 s\u1ed1ng ch\u1ec9\n\u0111\u01b0\u1ee3c c\u1ee9u nh\u1edd v\u00e0o m\u1ed9t ph\u00e9p m\u00e0u c\u00f4ng ngh\u1ec7...",
    L"Sylens: ...ZERO DAWN: m\u1ed9t h\u1ec7 th\u1ed1ng c\u1ea3i t\u1ea1o \u0111\u1ecba h\u00ecnh\nbao g\u1ed3m ch\u00edn ch\u1ee9c n\u0103ng ph\u1ee5...",
    L"Sylens: ...m\u1ed7i ph\u1ea7n \u0111\u00f3ng vai tr\u00f2 \u0111\u1ec3 t\u00e1i t\u1ea1o\nTr\u00e1i \u0110\u1ea5t t\u1eeb m\u1ed9t t\u1ea3ng \u0111\u00e1 c\u1eb1n c\u1ed7i...",
    L"Sylens: ...th\u00e0nh m\u1ed9t c\u1ea3nh quan xanh t\u01b0\u01a1i...",
    L"Sylens: ...\u0111\u01b0\u1ee3c ch\u0103m s\u00f3c v\u00e0 b\u1ea3o v\u1ec7",
    L"Sylens: b\u1edfi m\u00e1y m\u00f3c.",
    L"Sylens: V\u00e0 c\u00f9ng v\u1edbi c\u00f4 \u1ea5y, t\u00f4i \u0111\u00e3 kh\u00e1m ph\u00e1 ra b\u00ed m\u1eadt s\u00e2u\nth\u1eb3m nh\u1ea5t - b\u00ed m\u1eadt v\u1ec1 s\u1ef1 ra \u0111\u1eddi c\u1ee7a c\u00f4 \u1ea5y:",
    L"Sylens: R\u1eb1ng c\u00f4 \u1ea5y l\u00e0 b\u1ea3n sao c\u1ee7a ELISABET\nSOBECK, ng\u01b0\u1eddi \u0111\u00e3 t\u1ea1o ra Zero Dawn...",
    L"Sylens: ...\u0111\u01b0\u1ee3c sinh ra \u0111\u1ec3 ng\u0103n ch\u1eb7n m\u1ed9t \u0111\u1ee3t tuy\u1ec7t ch\u1ee7ng m\u1edbi,",
    L"Sylens: d\u1eabn \u0111\u1ea7u b\u1edfi HADES - m\u1ed9t AI t\u00e0n \u0111\u1ed9c...",
    L"Sylens: ...\u0111\u01b0\u1ee3c ban cho tri gi\u00e1c b\u1edfi m\u1ed9t T\u00cdN HI\u1ec6U B\u00cd \u1ea8N\nc\u00f3 ngu\u1ed3n g\u1ed1c kh\u00f4ng x\u00e1c \u0111\u1ecbnh.",
    L"Sylens: V\u00e0 v\u1edbi m\u1ed9t ch\u00fat gi\u00fap \u0111\u1ee1 t\u1eeb t\u00f4i...",
    L"Sylens: ...c\u00f4 \u1ea5y \u0111\u00e3 gi\u00e0nh chi\u1ebfn th\u1eafng trong tr\u1eadn chi\u1ebfn l\u1edbn\nt\u1ea1i th\u00e0nh ph\u1ed1 Meridian...",
    L"Sylens: ...tr\u1edf th\u00e0nh nh\u00e0 v\u00f4 \u0111\u1ecbch c\u1ee7a to\u00e0n th\u1ec3 nh\u00e2n lo\u1ea1i.",
    L"Sylens: Nh\u01b0ng d\u00f9 c\u00f4 \u1ea5y \u0111\u00e3 h\u1eefu \u00edch \u0111\u1ebfn \u0111\u00e2u,\ngi\u1edd t\u00f4i ph\u1ea3i b\u1ecf l\u1ea1i c\u00f4 \u1ea5y ph\u00eda sau.",
    L"Sylens: V\u00ec khi c\u00f4 \u1ea5y c\u1ed1 g\u1eafng s\u1eeda ch\u1eefa\nnh\u1eefng g\u00ec HADES \u0111\u00e3 ph\u00e1 h\u1ee7y...",
    L"Sylens: T\u00f4i \u0111\u00e3 kh\u00e1m ph\u00e1 ra nh\u1eefng \u0111i\u1ec1u m\u1edbi...",
    L"Sylens: M\u1ed9t th\u1ee9 b\u00e1o tr\u01b0\u1edbc c\u1ea3 s\u1ef1 h\u1ee7y di\u1ec7t...",
    L"Sylens: v\u00e0 c\u1ea3 c\u01a1 h\u1ed9i.",
};

struct DecimaStringHeader {
    uint32_t mRefCount;
    uint32_t mCrc;
    uint32_t mLength;
    uint32_t mCapacity;
};

struct RawArrayHeader {
    uint32_t mCount;
    uint32_t mCapacity;
    uint8_t *mEntries;
};

struct AttrLocation {
    const RTTIAttr *mAttr{nullptr};
    uint32_t mOffset{0};
};

static AttrLocation FindAttrWithOffset(const RTTICompound *compound, std::string_view attrName, uint32_t baseOffset = 0) {
    if (!compound)
        return {};

    for (const auto &attr: compound->Attrs()) {
        if (attr.mName && attrName == attr.mName)
            return {&attr, baseOffset + attr.mOffset};
    }

    for (const auto &base: compound->Bases()) {
        auto found = FindAttrWithOffset(base.mType, attrName, baseOffset + base.mOffset);
        if (found.mAttr)
            return found;
    }

    return {};
}

static uint32_t ReadEnumValue(const uint8_t *addr, uint8_t enumSize) {
    switch (enumSize) {
        case 1: return *addr;
        case 2: return *reinterpret_cast<const uint16_t *>(addr);
        case 4: return *reinterpret_cast<const uint32_t *>(addr);
        default: return *addr;
    }
}

static bool TryReadHeaderW(const wchar_t *str, DecimaStringHeader &outHdr, size_t &outLen) {
    __try {
        if (!str)
            return false;
        outHdr = *reinterpret_cast<const DecimaStringHeader *>(reinterpret_cast<uintptr_t>(str) - sizeof(DecimaStringHeader));
        outLen = std::wcslen(str);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool TryReadHeaderA(const char *str, DecimaStringHeader &outHdr, size_t &outLen) {
    __try {
        if (!str)
            return false;
        outHdr = *reinterpret_cast<const DecimaStringHeader *>(reinterpret_cast<uintptr_t>(str) - sizeof(DecimaStringHeader));
        outLen = std::strlen(str);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool ReplaceWStringField(void *fieldAddr, const wchar_t *newText, bool logFirst) {
    auto **slot = reinterpret_cast<const wchar_t **>(fieldAddr);
    const wchar_t *oldStr = *slot;

    DecimaStringHeader hdr{};
    size_t oldLen = 0;
    if (!TryReadHeaderW(oldStr, hdr, oldLen)) {
        if (logFirst)
            SubLog("  [W] TryReadHeaderW failed (ptr=%p)", oldStr);
        return false;
    }

    if (logFirst) {
        SubLog("  [W] old ptr=%p len=%zu hdr(ref=%u crc=0x%X len=%u cap=%u)",
               oldStr, oldLen, hdr.mRefCount, hdr.mCrc, hdr.mLength, hdr.mCapacity);
    }

    if (hdr.mLength != static_cast<uint32_t>(oldLen) || hdr.mCapacity < hdr.mLength || hdr.mRefCount == 0)
        return false;

    const size_t len = std::wcslen(newText);
    const size_t allocBytes = sizeof(DecimaStringHeader) + (len + 1) * sizeof(wchar_t);
    auto *raw = static_cast<uint8_t *>(gMemAlloc(allocBytes));
    if (!raw)
        return false;

    auto *newHdr = reinterpret_cast<DecimaStringHeader *>(raw);
    newHdr->mRefCount = 0x40000000;
    newHdr->mCrc = 0xFFFFFFFF;
    newHdr->mLength = static_cast<uint32_t>(len);
    newHdr->mCapacity = static_cast<uint32_t>(len);
    auto *data = reinterpret_cast<wchar_t *>(raw + sizeof(DecimaStringHeader));
    std::wmemcpy(data, newText, len + 1);

    *slot = data;
    return true;
}

static bool ReplaceUtf8StringField(void *fieldAddr, const wchar_t *newTextW, bool logFirst) {
    auto **slot = reinterpret_cast<const char **>(fieldAddr);
    const char *oldStr = *slot;

    DecimaStringHeader hdr{};
    size_t oldLen = 0;
    if (!TryReadHeaderA(oldStr, hdr, oldLen)) {
        if (logFirst)
            SubLog("  [A] TryReadHeaderA failed (ptr=%p)", oldStr);
        return false;
    }

    if (logFirst) {
        SubLog("  [A] old ptr=%p len=%zu hdr(ref=%u crc=0x%X len=%u cap=%u) sample=%.40s",
               oldStr, oldLen, hdr.mRefCount, hdr.mCrc, hdr.mLength, hdr.mCapacity, oldStr);
    }

    if (hdr.mLength != static_cast<uint32_t>(oldLen) || hdr.mCapacity < hdr.mLength || hdr.mRefCount == 0)
        return false;

    const int utf8Size = WideCharToMultiByte(CP_UTF8, 0, newTextW, -1, nullptr, 0, nullptr, nullptr);
    if (utf8Size <= 1)
        return false;
    const size_t len = static_cast<size_t>(utf8Size - 1);
    const size_t allocBytes = sizeof(DecimaStringHeader) + len + 1;
    auto *raw = static_cast<uint8_t *>(gMemAlloc(allocBytes));
    if (!raw)
        return false;

    auto *newHdr = reinterpret_cast<DecimaStringHeader *>(raw);
    newHdr->mRefCount = 0x40000000;
    newHdr->mCrc = 0xFFFFFFFF;
    newHdr->mLength = static_cast<uint32_t>(len);
    newHdr->mCapacity = static_cast<uint32_t>(len);
    auto *data = reinterpret_cast<char *>(raw + sizeof(DecimaStringHeader));
    WideCharToMultiByte(CP_UTF8, 0, newTextW, -1, data, utf8Size, nullptr, nullptr);

    *slot = data;
    return true;
}

static void PatchSubtitlesResource(RTTIRefObject *obj) {
    if (!obj)
        return;

    const bool isTarget = (obj->ObjectUUID == kRecapSubtitlesUUID);
    if (!isTarget)
        return;

    SubLog("Matched SubtitlesResource 51d49d73-50b2-934f-b1ed-3f545a2268b0!");

    const auto *subCompound = obj->GetRTTI()->AsCompound();
    if (!subCompound) {
        SubLog("  FAIL: subCompound null");
        return;
    }

    const auto subEventsLoc = FindAttrWithOffset(subCompound, "SubtitleEvents");
    if (!subEventsLoc.mAttr || !subEventsLoc.mAttr->mType) {
        SubLog("  FAIL: SubtitleEvents attr not found");
        return;
    }

    const auto *subEventsCont = subEventsLoc.mAttr->mType->AsContainer();
    if (!subEventsCont || !subEventsCont->mItemType) {
        SubLog("  FAIL: SubtitleEvents not container");
        return;
    }

    const auto *langCompound = subEventsCont->mItemType->AsCompound();
    if (!langCompound) {
        SubLog("  FAIL: langCompound null");
        return;
    }

    const auto langLoc = FindAttrWithOffset(langCompound, "Language");
    const auto eventsLoc = FindAttrWithOffset(langCompound, "Events");
    if (!langLoc.mAttr || !eventsLoc.mAttr || !eventsLoc.mAttr->mType) {
        SubLog("  FAIL: Language or Events attr not found");
        return;
    }

    const auto *langEnum = langLoc.mAttr->mType->AsEnum();
    const uint8_t enumSize = langEnum ? langEnum->mSize : 4;

    const auto *eventsCont = eventsLoc.mAttr->mType->AsContainer();
    if (!eventsCont || !eventsCont->mItemType) {
        SubLog("  FAIL: Events not container");
        return;
    }

    const auto *eventCompound = eventsCont->mItemType->AsCompound();
    if (!eventCompound) {
        SubLog("  FAIL: eventCompound null");
        return;
    }

    const auto textLoc = FindAttrWithOffset(eventCompound, "SubtitleText");
    if (!textLoc.mAttr || !textLoc.mAttr->mType) {
        SubLog("  FAIL: SubtitleText attr not found");
        return;
    }

    const char *textTypeName = "(non-atom)";
    if (const auto *atom = textLoc.mAttr->mType->AsAtom())
        textTypeName = atom->mTypeName ? atom->mTypeName : "(null)";

    SubLog("  subEventsOff=%u langOff=%u enumSize=%u eventsOff=%u textOff=%u textKind=%d textType=%s langSize=%u evSize=%u",
           subEventsLoc.mOffset, langLoc.mOffset, enumSize, eventsLoc.mOffset, textLoc.mOffset,
           static_cast<int>(textLoc.mAttr->mType->mKind), textTypeName,
           langCompound->mSize, eventCompound->mSize);

    auto *basePtr = reinterpret_cast<uint8_t *>(obj);
    auto *langArray = reinterpret_cast<RawArrayHeader *>(basePtr + subEventsLoc.mOffset);
    SubLog("  langArray count=%u cap=%u entries=%p", langArray->mCount, langArray->mCapacity, langArray->mEntries);
    if (!langArray->mEntries || langArray->mCount == 0)
        return;

    const size_t langElemSize = langCompound->mSize;
    const size_t eventElemSize = eventCompound->mSize;

    for (uint32_t li = 0; li < langArray->mCount; ++li) {
        uint8_t *langEntry = langArray->mEntries + li * langElemSize;
        const uint32_t langValue = ReadEnumValue(langEntry + langLoc.mOffset, enumSize);
        auto *evArray = reinterpret_cast<RawArrayHeader *>(langEntry + eventsLoc.mOffset);

        SubLog("  lang[%u]: val=%u evCount=%u", li, langValue, evArray ? evArray->mCount : 0);

        if (langValue != 1)
            continue;

        if (!evArray->mEntries || evArray->mCount < kRecapVietnamese.size() * 2) {
            SubLog("  SKIP: evCount too small (%u)", evArray ? evArray->mCount : 0);
            continue;
        }

        const bool isWide = (std::strstr(textTypeName, "WString") != nullptr || std::strstr(textTypeName, "wchar") != nullptr);
        const bool isUtf8 = (std::strcmp(textTypeName, "String") == 0);

        size_t replaced = 0;
        for (size_t i = 0; i < kRecapVietnamese.size() * 2; ++i) {
            uint8_t *evEntry = evArray->mEntries + i * eventElemSize;
            void *fieldAddr = evEntry + textLoc.mOffset;
            bool ok = false;
            if (i == 0) {
            auto *q = reinterpret_cast<const uint64_t *>(evEntry);
            SubLog("  RAW ev[0] (+0)=%016llX (+8)=%016llX (+16)=%016llX",
                   (unsigned long long)q[0], (unsigned long long)q[1], (unsigned long long)q[2]);
            if (q[0]) {
                auto *b = reinterpret_cast<const uint8_t *>(q[0]);
                SubLog("  RAW *q[0] = %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
                       b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
                       b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
            }
        }
            if (isUtf8) {
                ok = ReplaceUtf8StringField(fieldAddr, kRecapVietnamese[i / 2], i == 0);
            } else if (isWide) {
            auto **ptrSlot = reinterpret_cast<uint8_t **>(fieldAddr);
            uint8_t *oldBuf = *ptrSlot;
            if (oldBuf) {
                uint32_t oldCrc = *reinterpret_cast<const uint32_t *>(oldBuf + 4);
                const wchar_t *wnew = kRecapVietnamese[i / 2];
                const size_t wlen = wcslen(wnew);
                const size_t allocSize = 16 + (wlen + 1) * sizeof(wchar_t);
                auto *newBuf = static_cast<uint8_t *>(gMemAlloc(allocSize));
                if (newBuf) {
                    auto *hdr = reinterpret_cast<uint32_t *>(newBuf);
                    hdr[0] = 0x40000000u;
                    hdr[1] = oldCrc;
                    hdr[2] = static_cast<uint32_t>(wlen);
                    hdr[3] = static_cast<uint32_t>(wlen);
                    memcpy(newBuf + 16, wnew, (wlen + 1) * sizeof(wchar_t));
                    *ptrSlot = newBuf;
                    ok = true;
                }
            }
            } else {
                // Unknown atom name: try UTF-8 first, then UTF-16LE
                ok = ReplaceUtf8StringField(fieldAddr, kRecapVietnamese[i / 2], i == 0);
                if (!ok)
                    ok = ReplaceWStringField(fieldAddr, kRecapVietnamese[i / 2], i == 0);
            }
            if (ok)
                ++replaced;
        }
        SubLog("  DONE: replaced %zu / %zu events", replaced, kRecapVietnamese.size() * 2);
        break;
    }
}

class LocalizationListener final : public IStreamingSystem::Events {
public:
    std::unordered_map<GGUUID, std::string> localization;

    static LocalizationListener &Get() {
        static LocalizationListener instance;
        return instance;
    }

    void OnFinishLoadGroup(const Array<Ref<RTTIRefObject> > &inObjects) override {
        for (const auto &Object: inObjects) {
            const auto rttiName = Object->GetRTTI()->Name();

            if (rttiName == "LocalizedTextResource") {
                auto &text = const_cast<LocalizedTextResource &>(static_cast<const LocalizedTextResource &>(*Object));
                auto it = localization.find(text.ObjectUUID);

                if (it == localization.cend())
                    continue;

                auto actual = text.Text();
                auto replacement = it->second;

                if (actual == replacement)
                    continue;

                auto buffer = static_cast<char *>(gMemAlloc(replacement.size()));
                memcpy(buffer, replacement.data(), replacement.size());

                gMemFree(const_cast<char *>(text.mText));
                text.mText = static_cast<const char *>(buffer);
                text.mTextLength = static_cast<uint16_t>(replacement.size());
            } else if (rttiName == "SubtitlesResource") {
                PatchSubtitlesResource(const_cast<RTTIRefObject *>(&(*Object)));
            }
        }
    }
};

static StreamingManager *(*StreamingManager_Constructor)(StreamingManager *);

static StreamingManager *StreamingManager_Constructor_Hook(StreamingManager *manager) {
    auto result = StreamingManager_Constructor(manager);
    manager->mStreamingSystem->AddEventListener(&LocalizationListener::Get());
    return result;
}

void Injector::Attach() {
    // @formatter:off
    Offsets::MapAddress("RTTIFactory::sExportedSymbols", Offsets::OffsetFromInstruction("48 8B 3D ? ? ? ? 48 63 0D ? ? ? ? 40 88 6C 24 ? 48 89 7C 24 ? 48 8D 04 CF 48", 3) - 8);
    Offsets::MapAddress("StreamingManager::Instance", Offsets::OffsetFromInstruction("48 89 05 ? ? ? ? 41 83 FA 07 77 36 49 63 C2 41 8B 8C 83 ? ? ? ? 49 03 CB FF E1 48 8B 05", 3));
    Offsets::MapSignature("StreamingManager::StreamingManager", "48 89 5C 24 ? 48 89 6C 24 ? 48 89 74 24 ? 57 41 56 41 57 48 83 EC 20 33 DB 48 8D 05");
    Offsets::MapSignature("RTTIFactory::RegisterSymbols", "48 89 4C 24 ? 41 56 48 83 EC 50 48 89 5C 24 ? 48 8D 0D ? ? ? ? 48 89");
    // @formatter:on

    StreamingManager_Constructor = Offsets::ResolveID<"StreamingManager::StreamingManager", decltype(StreamingManager_Constructor)>();
    RTTIFactory_RegistersSymbols = Offsets::ResolveID<"RTTIFactory::RegisterSymbols", decltype(RTTIFactory_RegistersSymbols)>();

    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(reinterpret_cast<PVOID *>(&StreamingManager_Constructor), static_cast<PVOID>(StreamingManager_Constructor_Hook));
    DetourAttach(reinterpret_cast<PVOID *>(&RTTIFactory_RegistersSymbols), static_cast<PVOID>(RTTIFactory_RegistersSymbols_Hook));
    DetourTransactionCommit();

    std::ifstream stream{"localization.json"};
    if (stream.fail()) {
        return;
    }

    const auto json = nlohmann::json::parse(stream);

    auto &localization = LocalizationListener::Get().localization;
    for (auto it = json.cbegin(); it != json.cend(); ++it) {
        auto guid = GGUUID::Parse(it.key());
        auto text = it.value().get<std::string>();
        localization.emplace(guid, std::move(text));
    }
}

void Injector::Detach() {
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourDetach(reinterpret_cast<PVOID *>(&RTTIFactory_RegistersSymbols), static_cast<PVOID>(RTTIFactory_RegistersSymbols_Hook));
    DetourTransactionCommit();
}
