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
    L"Sylens: Suốt cả đời theo đuổi tri thức, một câu hỏi luôn ám ảnh tôi:",
    L"Sylens: Thế giới của chúng ta hình thành như thế nào?",
    L"Sylens: Các Cổ Nhân đã diệt vong từ\nnghìn năm trước...",
    L"Sylens: ...kích hoạt sự tuyệt chủng của toàn bộ sự sống.",
    L"Sylens: Cô ấy đã cho tôi thấy cách mọi thứ được tái sinh.",
    L"Sylens: Một cô bé bị ruồng bỏ,\nkhông biết gì về tầm quan trọng của chính mình.",
    L"Sylens: Qua cô ấy, tôi hiểu rằng sự sống chỉ\nđược cứu nhờ vào một phép màu công nghệ...",
    L"Sylens: ...ZERO DAWN: một hệ thống cải tạo địa hình\nbao gồm chín chức năng phụ...",
    L"Sylens: ...mỗi phần đóng vai trò để tái tạo\nTrái Đất từ một tảng đá cằn cỗi...",
    L"Sylens: ...thành một cảnh quan xanh tươi...",
    L"Sylens: ...được chăm sóc và bảo vệ",
    L"Sylens: bởi máy móc.",
    L"Sylens: Và cùng với cô ấy, tôi đã khám phá ra bí mật sâu\nthẳm nhất - bí mật về sự ra đời của cô ấy:",
    L"Sylens: Rằng cô ấy là bản sao của ELISABET\nSOBECK, người đã tạo ra Zero Dawn...",
    L"Sylens: ...được sinh ra để ngăn chặn một đợt tuyệt chủng mới,",
    L"Sylens: dẫn đầu bởi HADES - một AI tàn độc...",
    L"Sylens: ...được ban cho tri giác bởi một TÍN HIỆU BÍ ẨN\ncó nguồn gốc không xác định.",
    L"Sylens: Và với một chút giúp đỡ từ tôi...",
    L"Sylens: ...cô ấy đã giành chiến thắng trong trận chiến lớn\ntại thành phố Meridian...",
    L"Sylens: ...trở thành nhà vô địch của toàn thể nhân loại.",
    L"Sylens: Nhưng dù cô ấy đã hữu ích đến đâu,\ngiờ tôi phải bỏ lại cô ấy phía sau.",
    L"Sylens: Vì khi cô ấy cố gắng sửa chữa\nnhững gì HADES đã phá hủy...",
    L"Sylens: Tôi đã khám phá ra những điều mới...",
    L"Sylens: Một thứ báo trước cả sự hủy diệt...",
    L"Sylens: và cả cơ hội.",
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
