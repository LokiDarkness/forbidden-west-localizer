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

// ============================================================================
// Embedded Vietnamese recap subtitles for [65405:1] SubtitlesResource
// ObjectUUID: 51d49d73-50b2-934f-b1ed-3f545a2268b0
// English track has 50 events = 25 pairs (ShowInCensoredRegion: false/true)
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

struct WStringBuffer {
    uint32_t mRefCount;
    uint32_t mCrc;
    uint32_t mLength;
    uint32_t mCapacity;
    wchar_t mData[];
};

struct RawArrayHeader {
    uint32_t mCount;
    uint32_t mCapacity;
    uint8_t *mEntries;
};

static const RTTIAttr *FindAttrRecursive(const RTTICompound *compound, std::string_view attrName) {
    if (!compound)
        return nullptr;

    for (const auto &attr: compound->Attrs()) {
        if (attr.mName && attrName == attr.mName)
            return &attr;
    }

    for (const auto &base: compound->Bases()) {
        if (const auto *found = FindAttrRecursive(base.mType, attrName))
            return found;
    }

    return nullptr;
}

static bool VerifyWStringBufferLayout(const wchar_t *str) {
    __try {
        if (!str)
            return false;
        const auto *hdr = reinterpret_cast<const WStringBuffer *>(reinterpret_cast<uintptr_t>(str) - sizeof(WStringBuffer));
        const size_t len = std::wcslen(str);
        return hdr->mLength == static_cast<uint32_t>(len) && hdr->mCapacity >= hdr->mLength && hdr->mRefCount > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void ReplaceWStringField(void *fieldAddr, const wchar_t *newText) {
    auto **slot = reinterpret_cast<const wchar_t **>(fieldAddr);
    const wchar_t *oldStr = *slot;

    if (!VerifyWStringBufferLayout(oldStr))
        return;

    const size_t len = std::wcslen(newText);
    const size_t allocBytes = sizeof(WStringBuffer) + (len + 1) * sizeof(wchar_t);
    auto *buf = static_cast<WStringBuffer *>(gMemAlloc(allocBytes));
    if (!buf)
        return;

    // Immortal refcount prevents accidental double-free on group unload
    buf->mRefCount = 0x40000000;
    buf->mCrc = 0xFFFFFFFF;
    buf->mLength = static_cast<uint32_t>(len);
    buf->mCapacity = static_cast<uint32_t>(len);
    std::wmemcpy(buf->mData, newText, len + 1);

    *slot = buf->mData;
}

static void PatchSubtitlesResource(RTTIRefObject *obj) {
    if (!obj || !(obj->ObjectUUID == kRecapSubtitlesUUID))
        return;

    const auto *subCompound = obj->GetRTTI()->AsCompound();
    if (!subCompound)
        return;

    const auto *subEventsAttr = FindAttrRecursive(subCompound, "SubtitleEvents");
    if (!subEventsAttr || !subEventsAttr->mType)
        return;

    const auto *subEventsCont = subEventsAttr->mType->AsContainer();
    if (!subEventsCont || !subEventsCont->mItemType)
        return;

    const auto *langCompound = subEventsCont->mItemType->AsCompound();
    if (!langCompound)
        return;

    const auto *langAttr = FindAttrRecursive(langCompound, "Language");
    const auto *eventsAttr = FindAttrRecursive(langCompound, "Events");
    if (!langAttr || !eventsAttr || !eventsAttr->mType)
        return;

    const auto *eventsCont = eventsAttr->mType->AsContainer();
    if (!eventsCont || !eventsCont->mItemType)
        return;

    const auto *eventCompound = eventsCont->mItemType->AsCompound();
    if (!eventCompound)
        return;

    const auto *textAttr = FindAttrRecursive(eventCompound, "SubtitleText");
    if (!textAttr)
        return;

    auto *basePtr = reinterpret_cast<uint8_t *>(obj);
    auto *langArray = reinterpret_cast<RawArrayHeader *>(basePtr + subEventsAttr->mOffset);
    if (!langArray->mEntries || langArray->mCount == 0)
        return;

    const size_t langElemSize = langCompound->mSize;
    const size_t eventElemSize = eventCompound->mSize;

    for (uint32_t li = 0; li < langArray->mCount; ++li) {
        uint8_t *langEntry = langArray->mEntries + li * langElemSize;
        const auto langValue = *reinterpret_cast<const uint32_t *>(langEntry + langAttr->mOffset);

        // ELanguage::English == 0 (first language slot in SubtitlesResource_65405_1.json)
        if (langValue != 0)
            continue;

        auto *evArray = reinterpret_cast<RawArrayHeader *>(langEntry + eventsAttr->mOffset);
        if (!evArray->mEntries || evArray->mCount < kRecapVietnamese.size() * 2)
            continue;

        for (size_t i = 0; i < kRecapVietnamese.size() * 2; ++i) {
            uint8_t *evEntry = evArray->mEntries + i * eventElemSize;
            ReplaceWStringField(evEntry + textAttr->mOffset, kRecapVietnamese[i / 2]);
        }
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
