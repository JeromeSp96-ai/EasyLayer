#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <filesystem>
#include <fstream>
#include <set>
#include "SKSEMenuFramework.h"
namespace fs = std::filesystem;

constexpr const char* AREAS[] = { "Body", "Hands", "Face" };
struct Layer { std::string file; float op = 1, sat = 1, hue = 0, bri = 0; };
static std::vector<Layer> layers[3];
struct Target { ID3D11Texture2D* tex{}; ID3D11RenderTargetView* rtv{}; ID3D11ShaderResourceView* srv{}; UINT w{}, h{}; };
static Target out[3][2];
static RE::NiPointer<RE::NiTexture> orig[3][2];
static ID3D11VertexShader* vs; static ID3D11PixelShader* ps; static ID3D11Buffer* cb;
static ID3D11SamplerState* smp; static ID3D11BlendState* blend; static ID3D11DeviceContext* dc;

static auto& Gfx() { return RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData(); }
static ID3D11Device* Dev() { return reinterpret_cast<ID3D11Device*>(Gfx().forwarder); }

static const char* HLSL = R"(
Texture2D t:register(t0); SamplerState s:register(s0); cbuffer C:register(b0){float op,sat,hue,bri;};
struct V{float4 p:SV_Position;float2 u:TEXCOORD0;};
V vs(uint i:SV_VertexID){V o;o.u=float2((i<<1)&2,i&2);o.p=float4(o.u*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 ps(V i):SV_Target{float4 c=t.Sample(s,i.u);float3 k=0.57735,r=c.rgb;
 r=r*cos(hue)+cross(k,r)*sin(hue)+k*dot(k,r)*(1-cos(hue));
 r=lerp(dot(r,float3(.3,.59,.11)).xxx,r,sat)+bri;return float4(saturate(r),c.a*op);})";

static void Init() {
    if (ps) return;
    ID3DBlob *v{}, *p{};
    D3DCompile(HLSL, strlen(HLSL), nullptr, nullptr, nullptr, "vs", "vs_5_0", 0, 0, &v, nullptr);
    D3DCompile(HLSL, strlen(HLSL), nullptr, nullptr, nullptr, "ps", "ps_5_0", 0, 0, &p, nullptr);
    Dev()->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs);
    Dev()->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps);
    D3D11_BUFFER_DESC b{ 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
    Dev()->CreateBuffer(&b, nullptr, &cb);
    D3D11_SAMPLER_DESC s{}; s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; s.MaxLOD = D3D11_FLOAT32_MAX;
    Dev()->CreateSamplerState(&s, &smp);
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0] = { TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
        D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, 7 };  // Alpha der Haut bleibt erhalten
    Dev()->CreateBlendState(&bd, &blend);
    Dev()->CreateDeferredContext(0, &dc);
}

static RE::NiSourceTexture* Load(const std::string& path) {
    RE::NiPointer<RE::NiTexture> t;
    RE::BSShaderManager::GetTexture(path.c_str(), true, t, false);
    auto s = t ? netimmerse_cast<RE::NiSourceTexture*>(t.get()) : nullptr;
    return s && s->rendererTexture ? s : nullptr;
}
static ID3D11ShaderResourceView* Srv(RE::NiSourceTexture* t) { return reinterpret_cast<ID3D11ShaderResourceView*>(t->rendererTexture->resourceView); }

static void Draw(ID3D11ShaderResourceView* src, const Layer& l, bool color) {
    float c[4] = { l.op, color ? l.sat : 1.f, color ? l.hue * 0.0174533f : 0.f, color ? l.bri : 0.f };
    dc->UpdateSubresource(cb, 0, nullptr, c, 0, 0);
    dc->PSSetShaderResources(0, 1, &src);
    dc->Draw(3, 0);
}

// Basis + Ebenen in eigene Textur rechnen und in den Platzhalter einsetzen
static RE::NiSourceTexture* Compose(int a, int n, RE::NiSourceTexture* base) {
    Init();
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{}; Srv(base)->GetDesc(&vd);
    ID3D11Resource* res{}; Srv(base)->GetResource(&res);
    D3D11_TEXTURE2D_DESC d{}; static_cast<ID3D11Texture2D*>(res)->GetDesc(&d); res->Release();
    auto& o = out[a][n];
    if (o.w != d.Width || o.h != d.Height) {
        D3D11_TEXTURE2D_DESC td{ d.Width, d.Height, 0, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_GENERATE_MIPS };
        if (FAILED(Dev()->CreateTexture2D(&td, nullptr, &o.tex))) return nullptr;
        Dev()->CreateRenderTargetView(o.tex, nullptr, &o.rtv);
        Dev()->CreateShaderResourceView(o.tex, nullptr, &o.srv);
        o.w = d.Width; o.h = d.Height;
    }
    D3D11_VIEWPORT vp{ 0, 0, float(o.w), float(o.h), 0, 1 };
    dc->RSSetViewports(1, &vp);
    dc->OMSetRenderTargets(1, &o.rtv, nullptr);
    dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dc->VSSetShader(vs, nullptr, 0); dc->PSSetShader(ps, nullptr, 0);
    dc->PSSetConstantBuffers(0, 1, &cb); dc->PSSetSamplers(0, 1, &smp);
    Draw(Srv(base), {}, false);
    dc->OMSetBlendState(blend, nullptr, 0xffffffff);
    for (auto& l : layers[a]) {
        std::string stem = std::string("textures\\EasyLayer\\") + AREAS[a] + "\\" + l.file;
        RE::NiSourceTexture* t = nullptr;
        if (!n) { if (fs::exists("Data\\" + stem + ".dds")) t = Load(stem + ".dds"); }
        else for (auto suf : { "_msn.dds", "_n.dds" }) if (fs::exists("Data\\" + stem + suf)) { t = Load(stem + suf); break; }
        if (t) Draw(Srv(t), l, !n);
    }
    dc->GenerateMips(o.srv);
    ID3D11CommandList* list{}; dc->FinishCommandList(FALSE, &list);
    reinterpret_cast<ID3D11DeviceContext*>(Gfx().context)->ExecuteCommandList(list, TRUE);
    list->Release();
    auto slot = Load(std::string("textures\\EasyLayer\\_slots\\") + AREAS[a] + (n ? "_n.dds" : "_d.dds"));
    if (slot) {
        slot->rendererTexture->texture = reinterpret_cast<REX::W32::ID3D11Resource*>(o.tex);
        slot->rendererTexture->resourceView = reinterpret_cast<REX::W32::ID3D11ShaderResourceView*>(o.srv);
    }
    return slot;
}

static void Apply() {
    auto player = RE::PlayerCharacter::GetSingleton();
    auto root = player ? player->Get3D(false) : nullptr;
    if (!root) return;
    RE::BSVisit::TraverseScenegraphGeometries(root, [](RE::BSGeometry* g) {
        auto prop = g->lightingShaderProp_cast();
        auto mat = prop ? static_cast<RE::BSLightingShaderMaterialBase*>(prop->material) : nullptr;
        if (!mat || !mat->diffuseTexture || !mat->normalTexture) return RE::BSVisit::BSVisitControl::kContinue;
        auto f = mat->GetFeature();
        std::string name = mat->diffuseTexture->name.c_str();
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        int a = -1;
        if (name.find("_slots") != std::string::npos) a = name.find("hands_") != std::string::npos ? 1 : name.find("face_") != std::string::npos ? 2 : 0;
        else if (f == RE::BSShaderMaterial::Feature::kFaceGen) a = 2;
        else if (f == RE::BSShaderMaterial::Feature::kFaceGenRGBTint) a = name.find("hand") != std::string::npos ? 1 : 0;
        if (a < 0) return RE::BSVisit::BSVisitControl::kContinue;
        if (name.find("_slots") == std::string::npos) { orig[a][0] = mat->diffuseTexture; orig[a][1] = mat->normalTexture; }
        if (!orig[a][0]) return RE::BSVisit::BSVisitControl::kContinue;
        auto d = Compose(a, 0, static_cast<RE::NiSourceTexture*>(orig[a][0].get()));
        auto n = Compose(a, 1, static_cast<RE::NiSourceTexture*>(orig[a][1].get()));
        if (d && n) {  // eigene Materialkopie, damit NPCs unveraendert bleiben
            auto copy = static_cast<RE::BSLightingShaderMaterialBase*>(mat->Create());
            copy->CopyMembers(mat);
            copy->diffuseTexture.reset(d);
            copy->normalTexture.reset(n);
            prop->SetMaterial(copy, true);
        }
        return RE::BSVisit::BSVisitControl::kContinue;
    });
}

static const fs::path CFG = "Data\\SKSE\\Plugins\\EasyLayer.cfg";
static void Save() {
    std::ofstream o(CFG);
    for (int a = 0; a < 3; a++) for (auto& l : layers[a]) o << a << ' ' << l.op << ' ' << l.sat << ' ' << l.hue << ' ' << l.bri << ' ' << l.file << '\n';
}
static void Read() {
    std::ifstream in(CFG); int a; Layer l;
    while (in >> a >> l.op >> l.sat >> l.hue >> l.bri && std::getline(in >> std::ws, l.file)) if (a >= 0 && a < 3) layers[a].push_back(l);
}
static void Queue() { SKSE::GetTaskInterface()->AddTask(Apply); }

static void __stdcall Menu() {
    static int area = 0; bool dirty = false;
    for (int a = 0; a < 3; a++) if (ImGui::Selectable(AREAS[a], area == a)) area = a;
    ImGui::Separator();
    auto& v = layers[area];
    if (ImGui::BeginCombo("Ebene hinzufuegen", "...")) {
        std::set<std::string> names; std::error_code ec;
        for (auto& e : fs::directory_iterator(fs::path("Data\\textures\\EasyLayer") / AREAS[area], ec)) {
            if (e.path().extension() != ".dds") continue;
            auto s = e.path().stem().string();
            for (std::string suf : { "_msn", "_n" }) if (s.ends_with(suf)) { s.resize(s.size() - suf.size()); break; }
            names.insert(s);
        }
        for (auto& s : names) if (ImGui::Selectable(s.c_str(), false)) { v.insert(v.begin(), Layer{ s }); std::rotate(v.begin(), v.begin() + 1, v.end()); dirty = true; }
        ImGui::EndCombo();
    }
    // oberste Ebene zuerst anzeigen
    for (int i = int(v.size()) - 1; i >= 0; i--) {
        ImGui::PushID(i);
        ImGui::Separator();
        ImGui::Text("%s", v[i].file.c_str());
        dirty |= ImGui::SliderFloat("Deckkraft", &v[i].op, 0, 1);
        dirty |= ImGui::SliderFloat("Saettigung", &v[i].sat, 0, 2);
        dirty |= ImGui::SliderFloat("Farbton", &v[i].hue, -180, 180);
        dirty |= ImGui::SliderFloat("Helligkeit", &v[i].bri, -0.5f, 0.5f);
        int move = 0; bool del = false;
        if (ImGui::Button("Nach oben")) move = 1;
        if (ImGui::Button("Nach unten")) move = -1;
        if (ImGui::Button("Entfernen")) del = true;
        ImGui::PopID();
        if (del) { v.erase(v.begin() + i); dirty = true; break; }
        if (move && i + move >= 0 && i + move < int(v.size())) { std::swap(v[i], v[i + move]); dirty = true; break; }
    }
    if (ImGui::Button("Neu anwenden")) dirty = true;
    if (dirty) { Save(); Queue(); }
}

struct Equip : RE::BSTEventSink<RE::TESEquipEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* e, RE::BSTEventSource<RE::TESEquipEvent>*) override {
        if (e && e->actor && e->actor->IsPlayerRef()) Queue();
        return RE::BSEventNotifyControl::kContinue;
    }
};

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SKSE::Init(skse);
    SKSE::GetMessagingInterface()->RegisterListener([](SKSE::MessagingInterface::Message* m) {
        if (m->type == SKSE::MessagingInterface::kDataLoaded) {
            static Equip equip;
            RE::ScriptEventSourceHolder::GetSingleton()->AddEventSink<RE::TESEquipEvent>(&equip);
            Read();
            if (SKSEMenuFramework::IsInstalled()) { SKSEMenuFramework::SetSection("EasyLayer"); SKSEMenuFramework::AddSectionItem("Ebenen", Menu); }
        }
        if (m->type == SKSE::MessagingInterface::kPostLoadGame || m->type == SKSE::MessagingInterface::kNewGame) Queue();
    });
    return true;
}
