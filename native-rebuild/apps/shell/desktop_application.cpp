#include "apps/shell/desktop_application.h"
#include "apps/shell/desktop_service_lifecycle.h"
#include "platform/windows/text_util.h"
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/ui_stall_trace.h"
#include "apps/shell/calendar_session.h"
#include "platform/windows/calendar/todo_sheet_window.h"
#include "platform/windows/control_center/control_center_window.h"
#include "core/todo/todo_time.h"
#include "apps/shell/countdown_session.h"
#include "apps/shell/moments_session.h"
#include "apps/shell/balanced_game_policy.h"
#include "apps/shell/today_todo_session.h"
#include "apps/shell/desktop_icons_session.h"
#include "apps/shell/taskbar_session.h"
#include "core/settings/json_settings_codec.h"
#include "core/settings/settings_store.h"
#include "apps/shell/diagnostic_operations.h"
#include "apps/shell/diagnostic_job_session.h"
#include "apps/shell/self_check.h"
#include "core/application_settings/application_settings.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include "apps/shell/island_adapter.h"
#include "apps/shell/material_capture_permission.h"
#include "apps/shell/material_capture_permission_session.h"
#include "apps/shell/todo_board.h"
#include "apps/shell/glass_settings_session.h"
#include "apps/shell/external_lyrics.h"
#include "core/ui/clock_page_state.h"
#include "core/ui/system_feature_page_commands.h"
#include "platform/windows/clock_runtime.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/webview_page_window.h"
#include "platform/windows/reminder/local_reminder_runtime.h"
#include "platform/windows/shell_activation.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "apps/shell/widget_instances.h"
#include "apps/shell/clock_session.h"
#include <objbase.h>
#include <array>
#include <filesystem>
#include <set>
#include <map>
#include <chrono>
#include <fstream>
#include <iterator>
#include <optional>
#include <thread>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <utility>
#include <type_traits>

namespace lume::shell {
using namespace platform::windows;
namespace {
using lume::text::Utf8;
using lume::text::Wide;
TaskbarPaths TaskbarConfiguration(const DesktopApplicationOptions& options) {
    auto paths=options.taskbarPaths;
    if(options.verification)paths.allowSystemEffects=false;
    return paths;
}
MinimizeAnimationScope AnimationScope(const DesktopApplicationOptions& options) {
    if(!options.verification)return {};
    auto scope=options.verificationMinimizeScope;
    // An omitted verification fixture must never install desktop-wide hooks.
    if(!scope.threadId){scope.threadId=GetCurrentThreadId();scope.processId=GetCurrentProcessId();}
    return scope;
}
WallpaperSessionOptions WallpaperOptions(const DesktopApplicationOptions& options,bool balancedMode) {
    auto wallpaper=options.wallpaperOptions;
    wallpaper.verification=options.verification;
    wallpaper.balancedMode=balancedMode;
    return wallpaper;
}
ApplicationSettingsOptions SettingsOptions(const DesktopApplicationOptions& options) {
    auto settings=options.applicationSettings;
    settings.verification=options.verification;
    if(settings.uiAssetsDirectory.empty())settings.uiAssetsDirectory=options.uiAssetsDirectory;
    return settings;
}
class HomeCarouselStore final {
public:
    struct Item {
        std::string id;
        std::string title;
        std::string filename;
    };
    explicit HomeCarouselStore(std::string assetsDir) : assetsDir_(std::move(assetsDir)) { Load(); }
    std::wstring State() const {
        auto arr = nlohmann::json::array();
        for (const auto& item : items_) {
            arr.push_back({
                {"id", item.id},
                {"title", item.title},
                {"url", "https://lume-custom.local/carousel/" + item.filename}
            });
        }
        const auto dumped = nlohmann::json{{"version", 1}, {"type", "home-carousel-state"}, {"items", std::move(arr)}}.dump(-1, ' ', true);
        return std::wstring(dumped.begin(), dumped.end());
    }
    std::optional<std::wstring> HandleMessage(std::wstring_view message, HWND owner) {
        if (message.empty() || message.size() > 2048) return {};
        const auto json = nlohmann::json::parse(Utf8(std::wstring(message)), nullptr, false);
        if (!json.is_object() || json.value("version", 0) != 1 || json.value("scope", std::string{}) != "home-carousel")
            return {};
        const auto action = json.value("action", std::string{});
        if (action == "snapshot") return State();
        if (action == "import") return Import(owner, {});
        if (action == "remove") {
            const auto id = json.value("id", std::string{});
            if (!id.empty()) Remove(id);
            return State();
        }
        return {};
    }
    std::optional<std::wstring> Import(HWND owner, const std::vector<std::wstring>& dropped) {
        if (assetsDir_.empty()) return State();
        std::vector<std::wstring> sources = dropped;
        if (sources.empty()) sources = PickImages(owner);
        if (sources.empty()) return {};
        std::error_code error;
        const auto dir = CarouselDir();
        std::filesystem::create_directories(dir, error);
        if (error) return {};
        bool changed = false;
        for (const auto& srcPathStr : sources) {
            if (items_.size() >= 32) break;
            const std::filesystem::path src(srcPathStr);
            auto ext = src.extension().wstring();
            for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
            if (ext != L".png" && ext != L".jpg" && ext != L".jpeg" && ext != L".webp" && ext != L".bmp" && ext != L".avif")
                continue;
            const auto id = NextId();
            const auto filename = id + std::filesystem::path(ext).u8string();
            const auto dest = dir / std::filesystem::u8path(filename);
            if (!std::filesystem::copy_file(src, dest, std::filesystem::copy_options::overwrite_existing, error) || error) {
                error.clear();
                continue;
            }
            auto title = Utf8(src.stem().wstring());
            if (title.empty()) title = "本地轮播图";
            items_.push_back({id, std::move(title), filename});
            changed = true;
        }
        if (changed) Save();
        return State();
    }
private:
    std::filesystem::path CarouselDir() const {
        return assetsDir_.empty() ? std::filesystem::path{} : std::filesystem::u8path(assetsDir_) / L"carousel";
    }
    std::filesystem::path ManifestPath() const {
        return assetsDir_.empty() ? std::filesystem::path{} : std::filesystem::u8path(assetsDir_) / L"carousel.json";
    }
    std::string NextId() {
        return "slide-" + std::to_string(GetTickCount64()) + "-" + std::to_string(++seq_);
    }
    static std::vector<std::wstring> PickImages(HWND owner) {
        std::vector<std::wstring> result;
        IFileOpenDialog* dialog = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
            return result;
        DWORD opts = 0;
        if (SUCCEEDED(dialog->GetOptions(&opts)))
            dialog->SetOptions(opts | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT);
        const COMDLG_FILTERSPEC filter{L"图片文件", L"*.png;*.jpg;*.jpeg;*.webp;*.bmp;*.avif"};
        dialog->SetFileTypes(1, &filter);
        dialog->SetTitle(L"添加首页轮播图片");
        if (SUCCEEDED(dialog->Show(owner))) {
            IShellItemArray* array = nullptr;
            if (SUCCEEDED(dialog->GetResults(&array)) && array) {
                DWORD count = 0;
                if (SUCCEEDED(array->GetCount(&count))) {
                    for (DWORD i = 0; i < count && i < 32; ++i) {
                        IShellItem* item = nullptr;
                        if (SUCCEEDED(array->GetItemAt(i, &item)) && item) {
                            PWSTR p = nullptr;
                            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                                result.emplace_back(p);
                                CoTaskMemFree(p);
                            }
                            item->Release();
                        }
                    }
                }
                array->Release();
            }
        }
        dialog->Release();
        return result;
    }
    void Load() {
        items_.clear();
        const auto manifest = ManifestPath();
        if (manifest.empty()) return;
        std::ifstream in(manifest, std::ios::binary);
        if (!in) return;
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto json = nlohmann::json::parse(bytes, nullptr, false);
        if (!json.is_object() || !json.contains("items") || !json["items"].is_array()) return;
        std::error_code error;
        const auto dir = CarouselDir();
        for (const auto& entry : json["items"]) {
            if (!entry.is_object()) continue;
            const auto id = entry.value("id", std::string{});
            const auto title = entry.value("title", std::string{});
            const auto filename = entry.value("filename", std::string{});
            if (id.empty() || filename.empty() || filename.find("..") != std::string::npos ||
                filename.find_first_of("/\\") != std::string::npos) continue;
            if (!std::filesystem::is_regular_file(dir / std::filesystem::u8path(filename), error)) continue;
            items_.push_back({id, title.empty() ? filename : title, filename});
            if (items_.size() >= 32) break;
        }
    }
    void Save() const {
        const auto manifest = ManifestPath();
        if (manifest.empty()) return;
        std::error_code error;
        std::filesystem::create_directories(manifest.parent_path(), error);
        auto arr = nlohmann::json::array();
        for (const auto& item : items_) {
            arr.push_back({{"id", item.id}, {"title", item.title}, {"filename", item.filename}});
        }
        const auto tmp = std::filesystem::path(manifest).concat(L".tmp");
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out << nlohmann::json{{"version", 1}, {"items", std::move(arr)}}.dump(2);
        }
        MoveFileExW(tmp.c_str(), manifest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    void Remove(const std::string& id) {
        const auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& entry) { return entry.id == id; });
        if (it == items_.end()) return;
        std::error_code error;
        std::filesystem::remove(CarouselDir() / std::filesystem::u8path(it->filename), error);
        items_.erase(it);
        Save();
    }
    std::string assetsDir_;
    std::vector<Item> items_;
    std::uint64_t seq_ = 0;
};
}
struct DesktopApplication::State {
    void DrainMaterialCapturePermission() {
        const auto result=materialPermission.Drain();
        if(exiting||!result)return;
        if(result->native)DispatchNativeMaterial(*result->native,true);
        else Dispatch(result->command,true,result->target);
    }
    void DispatchNativeMaterial(NativeMaterialRequest,bool=false){
        Wake();
    }
    // Both desktop entry points use the same editor and TodoSession.
    void OpenIslandTodoEditor(const std::string& id,calendar::Date day,HWND sourceWindow=nullptr){
        if(exiting||!todos)return;
        if(islandEditor.IsOpen()){SetForegroundWindow(islandEditor.Handle());return;}
        const auto snapshot=todos->Read();
        if(!snapshot.writable)return;
        const auto& time=todos->Time();const auto now=WindowsLocalTime::NowMillis();
        todo::Command seed;seed.scope=snapshot.scope;std::optional<todo::TaskView> existing;
        if(!id.empty()){
            const auto found=std::find_if(snapshot.tasks.begin(),snapshot.tasks.end(),[&](const auto& t){return t.id==id&&!t.deletedAt;});
            if(found==snapshot.tasks.end())return;
            existing=*found;seed.id=found->id;seed.type=todo::CommandType::Update;
        } else {
            seed.patch.schedule=todo::DefaultSchedule(day,now,time);
            if(!seed.patch.schedule)return;
        }
        OpenIslandSheet(std::move(seed),std::move(existing),now,sourceWindow,TodoSheetWindow::Mode::Task,
            [this](const todo::Command& command){
                todo::CommandResult result;result.error=todo::Error::ReadOnly;
                if(exiting||!todos)return result;
                return todos->Dispatch(command);
            });
    }
    void OpenIslandSheet(todo::Command seed,std::optional<todo::TaskView> existing,todo::Millis now,
                         HWND sourceWindow,TodoSheetWindow::Mode mode,TodoSheetWindow::Save save,
                         std::optional<TodoSheetWindow::CountdownAppearance> countdownAppearance={}){
        HWND owner=sourceWindow;
        if(!owner&&mode==TodoSheetWindow::Mode::Task)owner=dynamicIsland.Handle();
        RECT anchor{};
        if(!IsWindow(owner)||!GetWindowRect(owner,&anchor))return;
        const unsigned dpi=GetDpiForWindow(owner);
        calendar::Preferences appearance;appearance.ActiveAppearance().material=calendar::Material::FrostedGlass;
        islandEditor.Open(instance,owner,anchor,dpi,appearance,todos->Time(),
            std::move(seed),now,std::move(existing),std::move(save),{},WindowsLocalTime::NowMillis,mode,countdownAppearance);
    }
    void OpenIslandCountdownEditor(HWND owner){
        if(exiting||!todos)return;
        if(islandEditor.IsOpen()){SetForegroundWindow(islandEditor.Handle());return;}
        const auto& time=todos->Time();const auto now=WindowsLocalTime::NowMillis();
        const auto current=dynamicIsland.CountdownSettings();
        const auto localNow=time.ToLocal(now);
        const auto date=current.date>0?calendar::AddDays({1970,1,1},current.date):
            (localNow?std::optional<calendar::Date>{localNow->date}:std::nullopt);
        if(!date)return;
        const auto schedule=todo::DefaultSchedule(*date,now,time);if(!schedule)return;
        todo::TaskView existing;existing.id="lume-countdown";existing.title=current.title;existing.schedule=*schedule;existing.day=*date;
        if(current.reminder){existing.reminder.kind=todo::ReminderKind::Relative;existing.reminder.leadMilliseconds=0;}
        todo::Command seed;seed.type=todo::CommandType::Update;seed.id=existing.id;
        std::optional<TodoSheetWindow::CountdownAppearance> appearance;
        const bool solid=current.style==IslandCountdownStyle::Violet;
        appearance.emplace();
        appearance->singleColor=solid;appearance->textColor=current.textColor;
        appearance->backgroundColor=solid?current.solidColor:current.backgroundColor;
        appearance->textAlpha=current.textAlpha;appearance->backgroundAlpha=solid?current.solidAlpha:current.backgroundAlpha;
        appearance->countUp=current.countUp;
        OpenIslandSheet(std::move(seed),std::move(existing),now,owner,TodoSheetWindow::Mode::Countdown,
            [this,date](const todo::Command& command){
                todo::CommandResult result;
                result.error=todo::Error::WriteFailed;
                if(exiting||command.type!=todo::CommandType::Update)return result;
                auto next=dynamicIsland.CountdownSettings();
                if(command.patch.title)next.title=*command.patch.title;
                auto target=*date;
                if(command.patch.schedule){
                    const auto local=todos->Time().ToLocal(command.patch.schedule->startAt);
                    if(!local){result.error=todo::Error::InvalidTime;return result;}
                    target=local->date;
                }
                next.date=calendar::DaysSinceUnixEpoch(target);
                if(next.date<=0){result.error=todo::Error::InvalidTime;return result;}
                if(command.patch.reminder)next.reminder=command.patch.reminder->kind!=todo::ReminderKind::None;
                if(const auto colors=islandEditor.CountdownColors()){
                    next.countUp=colors->countUp;
                    if(colors->singleColor){next.solidColor=colors->backgroundColor;next.solidAlpha=colors->backgroundAlpha;}
                    else{next.textColor=colors->textColor;next.backgroundColor=colors->backgroundColor;
                        next.textAlpha=colors->textAlpha;next.backgroundAlpha=colors->backgroundAlpha;}
                }
                if(dynamicIsland.SaveCountdownSettings(std::move(next))){
                    result.ok=result.committed=result.changed=true;result.error=todo::Error::None;
                }
                return result;
            },appearance);
    }
    // The countdown widget's title and date, in the editor the island's countdown uses.
    void OpenCountdownWidgetEditor(HWND owner,const countdown::Event& current,std::function<bool(std::string,int)> save){
        if(exiting||!todos)return;
        if(islandEditor.IsOpen()){SetForegroundWindow(islandEditor.Handle());return;}
        const auto& time=todos->Time();const auto now=WindowsLocalTime::NowMillis();
        const auto localNow=time.ToLocal(now);
        const auto date=current.date>0?calendar::AddDays({1970,1,1},current.date):
            (localNow?std::optional<calendar::Date>{localNow->date}:std::nullopt);
        if(!date)return;
        const auto schedule=todo::DefaultSchedule(*date,now,time);if(!schedule)return;
        todo::TaskView existing;existing.id="lume-countdown-widget";existing.title=current.title;existing.schedule=*schedule;existing.day=*date;
        todo::Command seed;seed.type=todo::CommandType::Update;seed.id=existing.id;
        OpenIslandSheet(std::move(seed),std::move(existing),now,owner,TodoSheetWindow::Mode::Countdown,
            [this,date,title=current.title,save=std::move(save)](const todo::Command& command){
                todo::CommandResult result;
                result.error=todo::Error::WriteFailed;
                if(exiting||command.type!=todo::CommandType::Update)return result;
                auto text=command.patch.title?*command.patch.title:title;
                // The widget keeps a short title: cut at a character boundary.
                if(text.size()>countdown::kTitleLimit){
                    std::size_t end=countdown::kTitleLimit;
                    while(end>0&&(static_cast<unsigned char>(text[end])&0xc0)==0x80)--end;
                    text.resize(end);
                }
                auto target=*date;
                if(command.patch.schedule){
                    const auto local=todos->Time().ToLocal(command.patch.schedule->startAt);
                    if(!local){result.error=todo::Error::InvalidTime;return result;}
                    target=local->date;
                }
                const int days=calendar::DaysSinceUnixEpoch(target);
                if(days<=0){result.error=todo::Error::InvalidTime;return result;}
                if(save(std::move(text),days)){result.ok=result.committed=result.changed=true;result.error=todo::Error::None;}
                return result;
            });
    }
    // Music from another player, for its minimized window in the Dock.
    std::optional<NowPlaying> NowPlayingCover() {
        const auto media=systemMedia.Snapshot();
        if(!media||media->app.empty()||media->artwork.empty())return std::nullopt;
        if(media->artwork!=dockCoverKey){dockCoverKey=media->artwork;dockCover=platform::windows::DecodeMediaArtwork(dockCoverKey);}
        if(!dockCover)return std::nullopt;
        return NowPlaying{media->app,dockCover};
    }
    DynamicIslandSessionOptions IslandOptions() {
        DynamicIslandSessionOptions value;
        value.preferencesPath=options.dynamicIslandPreferencesPath;
        value.notify=[this](const std::wstring& message){if(!exiting){Post(message);Wake();}};
        if(!options.verification) {
            value.externalMedia=[this]{
                auto media=systemMedia.Snapshot();
                if(media)externalLyrics.Apply(*media);
                else externalLyrics.Clear();
                return media;
            };
            value.externalControl=[this](dynamic_island::Action action){systemMedia.Control(action);};
            value.externalSetPlaying=[this](bool playing){systemMedia.SetPlaying(playing);};
        }
        value.openSettings=[this]{Open(ManagerPage::DynamicIsland);};
        value.openReminderSettings=[this]{
            if(exiting)return;
            islandSettingsSection="notifications";
            Open(ManagerPage::DynamicIsland);
        };
        value.openCountdownSettings=[this]{
            if(exiting)return;
            const auto island=dynamicIsland.Handle();
            OpenIslandCountdownEditor(IsWindow(island)?island:window.Handle());
        };
        value.editWidget=[this](dynamic_island::ExpandedWidget widget,HWND owner){
            if(widget==dynamic_island::ExpandedWidget::Countdown){OpenIslandCountdownEditor(owner);return;}
            islandSettingsSection=dynamic_island::ExpandedWidgetIds[static_cast<std::size_t>(widget)];
            Open(ManagerPage::DynamicIsland);
        };
        value.previewWallpaper=[] {
            wchar_t executable[32768]{};
            const auto length=GetModuleFileNameW(nullptr,executable,32768);
            if(!length||length>=32768)return std::wstring{};
            return (std::filesystem::path(executable).parent_path()/L"ui/assets/island-preview/forest.jpg").wstring();
        };
        value.todos.forDay=[this](calendar::Date day){return exiting?std::vector<platform::windows::IslandTodo>{}:islandTodos.ForDay(day);};
        value.todos.find=[this](const std::string& id)->std::optional<platform::windows::IslandTodo>{if(exiting)return std::nullopt;return islandTodos.Find(id);};
        value.todos.hasTodos=[this](calendar::Date day){return !exiting&&islandTodos.HasTodos(day);};
        value.todos.toggle=[this](const platform::windows::IslandTodo& row){if(!exiting)islandTodos.Toggle(row);};
        value.todos.openCalendar=[this]{if(!exiting)Open(ManagerPage::TodayTodo);};
        value.todos.openTask=[this](const std::string&){if(!exiting)Open(ManagerPage::TodayTodo);};
        value.todos.writable=[this]{return !exiting&&todos&&todos->Read().writable;};
        value.todos.edit=[this](const std::string& id,calendar::Date day){OpenIslandTodoEditor(id,day);};
        value.todos.remove=[this](const platform::windows::IslandTodo& row){if(!exiting)islandTodos.Remove(row);};
        return value;
    }
    State(HINSTANCE instance,DesktopApplicationOptions options):instance(instance),options(std::move(options)),
        diagnostics(diagnostics::FeatureEnabled ? this->options.diagnosticsPath : std::string{}),
        preferences(store.Load(this->options.clockPreferencesPath)),
        clock(this->options.clockPreferencesPath,ui::PageCommand::ClockInstanceFirst,ui::PageCommand::ClockEnable,
            [this](const std::wstring& message,bool attention){
                if(exiting)return;
                Post(message);if(attention)Open(ManagerPage::Clock);Wake();},
            [this,instance](std::string path,ClockSession::Notify notify){
                const auto open=[this,file=path]{if(!exiting){clock.Show(file);Open(ManagerPage::Clock);}};
                if(path==this->options.clockPreferencesPath)
                    return std::make_unique<ClockSession>(instance,preferences.clock,[this](const settings::ClockSettings& value){
                        auto next=preferences;next.clock=value;
                        if(!store.Save(this->options.clockPreferencesPath,next))return false;
                        preferences=std::move(next);return true;
                    },std::move(notify),open);
                auto own=std::make_shared<settings::SettingsSnapshot>(store.Load(path));
                return std::make_unique<ClockSession>(instance,own->clock,[this,path,own](const settings::ClockSettings& value){
                    auto next=*own;next.clock=value;
                    if(!store.Save(path,next))return false;
                    *own=std::move(next);return true;
                },std::move(notify),open);},
            [](const ClockSession& session){return session.Snapshot().enabled;}),
        todos(std::make_shared<TodoSession>(this->options.calendarPreferencesPath)),
        todayTodo(instance,this->options.todayTodoPreferencesPath,
            Notifier(),
            [this]{Open(ManagerPage::TodayTodo);},todos->Port(),nullptr,
            [this](const std::string& id,calendar::Date day,HWND owner){OpenIslandTodoEditor(id,day,owner);}),
        countdown(this->options.countdownPreferencesPath,ui::PageCommand::CountdownInstanceFirst,ui::PageCommand::CountdownEnable,
            Notifier(ManagerPage::Countdown),
            [this,instance](std::string path,CountdownSession::Notify notify){
                auto open=[this,file=path]{countdown.Show(file);Open(ManagerPage::Countdown);};
                auto session=std::make_unique<CountdownSession>(instance,std::move(path),std::move(notify),std::move(open));
                session->SetEditor([this](HWND owner,const countdown::Event& current,std::function<bool(std::string,int)> save){
                    OpenCountdownWidgetEditor(owner,current,std::move(save));});
                return session;},
            [](const CountdownSession& session){return session.Snapshot().enabled;}),
        moments(this->options.momentsPreferencesPath,ui::PageCommand::MomentsInstanceFirst,ui::PageCommand::MomentsEnable,
            Notifier(ManagerPage::Moments),
            [this,instance](std::string path,MomentsSession::Notify notify){
                auto open=[this,file=path]{moments.Show(file);Open(ManagerPage::Moments);};
                return std::make_unique<MomentsSession>(instance,std::move(path),std::move(notify),std::move(open));},
            [](const MomentsSession& session){return session.Snapshot().enabled;}),
        dock(instance,[this]{auto value=this->options.dock;value.verification=this->options.verification;
                value.animationScope=AnimationScope(this->options);
                value.managerWindow=[this]{return window.Handle();};
                if(!value.nowPlaying)value.nowPlaying=[this]{return NowPlayingCover();};return value;}(),
            Notifier(ManagerPage::Dock),
            [this]{Open(ManagerPage::Home);},[this]{Open(ManagerPage::Dock);},[this]{return visible;}),
        systemMedia(),
        dynamicIsland(instance, IslandOptions()),
        desktopIcons(instance,this->options.desktopIconsPreferencesPath,
            Notifier(ManagerPage::Icons),
            nullptr,this->options.verification&&this->options.verificationDesktopIcons?
                this->options.verificationDesktopIcons:FindDesktopIconsTargets),
        taskbar(instance,TaskbarConfiguration(this->options),
            Notifier(ManagerPage::Taskbar),
            nullptr,this->options.verification?this->options.verificationTaskbar:TaskbarRuntime::PortFactory{}),
        applicationSettings(instance,SettingsOptions(this->options),
            [this](const std::wstring& message){
                if(!applicationSettings.HasWork()) {
                    const auto settings=applicationSettings.Preferences();
                    window.SetInterfaceScale(settings.interfaceScale);
                    SetGamePreferences(settings);
                }
                Post(message);
                if(!exiting){dynamicIsland.SetEnglish(applicationSettings.Preferences().language=="en");lume::platform::windows::TodoSheetWindow::SetEnglish(applicationSettings.Preferences().language=="en");lume::platform::windows::ControlCenterWindow::SetEnglish(applicationSettings.Preferences().language=="en");Wake();}
            },
            [this](bool balanced){return wallpaper.SetBalancedMode(balanced);}),
        wallpaper(instance,WallpaperOptions(this->options,applicationSettings.BalancedMode()),
            Poster()),
        homeCarousel(this->options.uiAssetsDirectory),
        reminders(instance,files,todos->BaseDirectory().empty()?std::string{}:todos->BaseDirectory()+"/local/reminder-ledger.json",
            LocalReminderPorts{[this]{return todos->Read();},&todos->Time(),WindowsLocalTime::NowMillis,
                [this]{todos->RefreshTime();},[this](const std::string&){if(!exiting){Open(ManagerPage::TodayTodo);return true;}return false;},
                [this]{ReminderStatus();Wake();},
                this->options.verification ? this->options.verificationReminderAllowed : std::function<bool()>{},
                [this](const ReminderNotice& notice){return !exiting&&dynamicIsland.ShowNotice(notice.taskId,notice.title,notice.time);},
                [this](const ReminderNotice& notice){if(!exiting)dynamicIsland.RecordTodoReminder(notice.title,notice.time,notice.taskId);}}) {
        todos->SetChanged([this]{
            if(exiting)return;
            islandTodos.Changed();
            todayTodo.Refresh();dynamicIsland.RefreshTodos();
            if(remindersStarted)reminders.Refresh();
            if(ready&&visible)Post(todoBoard.State());
        });
        window.ConfigureWallpaper(
            [this](const ui::WallpaperPageCommand& command){
                if(exiting)return;
                if(command.action==ui::WallpaperAction::Stats||command.action==ui::WallpaperAction::Like||
                    command.action==ui::WallpaperAction::EndStats) return;
                wallpaper.HandlePage(command,window.Handle());
            },
            wallpaper.MediaDirectory(),
            [this](std::vector<std::wstring> paths){wallpaper.HandleDroppedFiles(std::move(paths));});
        window.ConfigureCustomAssets(
            this->options.uiAssetsDirectory.empty()?std::wstring{}:Wide(this->options.uiAssetsDirectory),
            [this](std::vector<std::wstring> paths){
                if(exiting)return;
                if(const auto reply=homeCarousel.Import(window.Handle(),paths))Post(*reply);
            });
        window.SetInterfaceScale(applicationSettings.Preferences().interfaceScale);
        window.ConfigureThreadWake(lume::window_ids::ShellWakeMessage,[this]{DrainPendingWork();});
        window.ConfigureApplicationCommands([this](std::wstring_view message){
            if(exiting)return;
            if(const auto report=ParseDiagnosticReportCommand(message)) {
                if(report->action=="open-logs")OpenLogFolder();
                else if(report->action=="copy")StartDiagnosticJob(DiagnosticJob::Copy,report->note);
                else if(report->action=="self-check")StartDiagnosticJob(DiagnosticJob::Check,{});
                else if(report->action!="open-help")StartDiagnosticJob(DiagnosticJob::Report,report->note);
                return;
            }
            if(const auto diagnosticsAction=diagnostics::ParseCommand(message)) {
                if(!diagnostics::FeatureEnabled)return;
                if(*diagnosticsAction==diagnostics::Action::Clear)diagnosticOperations.Clear();
                PostDiagnosticsState();
            } else if(const auto command=ui::ParseApplicationSettingsPageJson(message)) {
                if(command->action==ui::ApplicationSettingsAction::PreviewInterfaceScale) {
                    window.SetInterfaceScale(command->scalePercent);
                    return;
                }
                if(const auto reply=applicationSettings.HandlePage(*command,window.Handle()))Post(*reply);
            } else if(const auto carouselReply=homeCarousel.HandleMessage(message,window.Handle())) {
                Post(*carouselReply);
            } else if(const auto notificationReply=dynamicIsland.HandleNotifications(message)){
                Post(*notificationReply);
            }
            else if(const auto toolsReply=dynamicIsland.HandleTools(message))Post(*toolsReply);
            else if(const auto glassReply=glassSettings.Handle(message))Post(*glassReply);
            else if(const auto boardReply=todoBoard.Handle(message))Post(*boardReply);
        });
        const MaterialSelectionHandler selectMaterial=[this](ui::PageCommand command,HWND source){Dispatch(command,false,source);};
        {
            namespace scope=lume::platform::windows::glass_scope;
            const auto reset=[this](uint32_t which){glassSettings.ResetScope(which);glassSettings.Flush();};
            const auto changed=[this]{if(!exiting)Post(glassSettings.State());};
            clock.SetGlassKind(scope::Clock,reset,changed);
            countdown.SetGlassKind(scope::Countdown,reset,changed);
            moments.SetGlassKind(scope::Moments,reset,changed);
            glassSettings.SetResolver([this](uint32_t kind){
                return kind==scope::Clock?clock.SelectedGlassScope():
                    kind==scope::Countdown?countdown.SelectedGlassScope():
                    kind==scope::Moments?moments.SelectedGlassScope():kind;
            });
        }
        clock.SetOwner([this]{return window.Handle();});
        countdown.SetMaterialSelectionHandler(selectMaterial);
        countdown.SetOwner([this]{return window.Handle();});
        moments.SetMaterialSelectionHandler(selectMaterial);
        moments.SetOwner([this]{return window.Handle();});
        todayTodo.SetMaterialSelectionHandler(selectMaterial);
        dock.SetMaterialSelectionHandler(selectMaterial);
        dynamicIsland.SetMaterialSelectionHandler(selectMaterial);
        window.ConfigureVisibility([this](bool visible){
            dynamicIsland.SetToolsVisible(visible&&ready&&!exiting);
            if(!visible)materialPermission.Cancel();
            if(!visible)dynamicIsland.ReleasePreview();
            if(visible && ready && !exiting) PostCurrentState();
        });
        ConfigureServiceLifecycle();
    }
    std::function<void(const std::wstring&)> Poster(){return [this](const std::wstring& message){Post(message);Wake();};}
    // The same, and on attention brings the manager up on page.
    std::function<void(const std::wstring&,bool)> Notifier(std::optional<ManagerPage> page={}){
        return [this,page](const std::wstring& message,bool attention){Post(message);if(attention&&page)Open(*page);Wake();};
    }
    void ConfigureServiceLifecycle(){
        const auto start=[](auto& service){return [target=&service]{target->Restore();};};
        const auto stop=[](auto& service){return [target=&service]{
            if constexpr(std::is_same_v<decltype(target->Shutdown()),bool>)return target->Shutdown();
            else {target->Shutdown();return true;}
        };};
        lifecycle.Add({"wallpaper",150,start(wallpaper),stop(wallpaper),[this]{return wallpaper.HasWork();}});
        lifecycle.Add({"clock",290,start(clock),stop(clock),[this]{return clock->Running();}});
        lifecycle.Add({"countdown",264,start(countdown),stop(countdown),[this]{return countdown.Handle()!=nullptr;}});
        lifecycle.Add({"moments",266,start(moments),stop(moments),[this]{return moments.Handle()!=nullptr;}});
        lifecycle.Add({"today-todo",230,start(todayTodo),stop(todayTodo),[this]{return todayTodo.Handle()!=nullptr;}});
        lifecycle.Add({"desktop-icons",200,start(desktopIcons),stop(desktopIcons),[this]{return desktopIcons.Running()||desktopIcons.HasRecovery();}});
        lifecycle.Add({"taskbar",310,start(taskbar),stop(taskbar),[this]{return taskbar.HasWork()||(taskbar.Preferences().enabled&&taskbar.Preferences().transparentTaskbar);}});
        lifecycle.Add({"dock",40,start(dock),stop(dock),[this]{return dock.Running()||dock.Snapshot().enabled;}});
        lifecycle.Add({"island",50,[this]{
            const bool english=applicationSettings.Preferences().language=="en";
            dynamicIsland.SetEnglish(english);TodoSheetWindow::SetEnglish(english);ControlCenterWindow::SetEnglish(english);dynamicIsland.Restore();
        },stop(dynamicIsland),[this]{return dynamicIsland.Running();}});
        lifecycle.Add({"application-settings",142,start(applicationSettings),stop(applicationSettings),[this]{return applicationSettings.HasWork();}});
        lifecycle.Add({"diagnostic-jobs",10,{},stop(diagnosticJobs),{}});
        lifecycle.Add({"material-permission",20,{},[this]{materialPermission.Cancel();return true;},{}});
        lifecycle.Add({"settings-flush",144,{},[this]{applicationSettings.FlushPreferences();glassSettings.Flush();return true;},{}});
        lifecycle.Add({"settings-join",160,{},[this]{applicationSettings.JoinShutdown();return true;},{}});
        lifecycle.Add({"reminders",180,{},stop(reminders),[this]{return reminders.HasWork();}});
    }
    ~State(){todos->SetChanged({});lifecycle.Shutdown();}
    ReminderAppearance Appearance()const{
        ReminderAppearance out;
        out.foreground=RGB(255,255,255);
        out.accent=RGB(10,132,255);
        return out;
    }
    void ReminderStatus(){
        if(!ready||exiting)return;
        Post(reminders.Error()==LocalReminderError::None
            ?L"{\"version\":1,\"type\":\"reminder-status\",\"available\":true}"
            :L"{\"version\":1,\"type\":\"reminder-status\",\"available\":false}");
    }
    void Wake(){if(thread)PostThreadMessageW(thread,lume::window_ids::ShellWakeMessage,0,0);}
    void RecordDiagnosticMessage(std::string_view bytes) {diagnosticOperations.Record(bytes);}
    void Post(const std::wstring& message){
        TraceState(message);
        bool newEvent=false;
        bool mismatchChanged=false;
        if constexpr(diagnostics::FeatureEnabled) {
          const auto bytes=Utf8(message);
          if(!bytes.empty()) {
            const auto before=diagnostics.Snapshot();
            RecordDiagnosticMessage(bytes);
            const auto after=diagnostics.Snapshot();
            newEvent=LatestEventIdentity(before)!=LatestEventIdentity(after);
            mismatchChanged=before.value("mismatches",nlohmann::json::array())!=
                after.value("mismatches",nlohmann::json::array());
        } }
        window.Post(message);
        const auto observer=options.onMessage;
        if(options.verification&&observer)observer(message);
        if((newEvent||mismatchChanged)&&ready&&visible&&!exiting)PostDiagnosticsState();
        if(newEvent&&!visible&&!exiting)NotifyDiagnosticIssue();
    }
    // Each module state change that touches its health goes to the runtime
    // log, so a report shows when (and in which order) things went wrong.
    void TraceState(const std::wstring& message) {
        if(options.verification||message.size()>262144||message.find(L"-state\"")==std::wstring::npos)return;
        const auto value=nlohmann::json::parse(Utf8(message),nullptr,false);
        if(!value.is_object())return;
        const auto type=value.value("type",std::string{});
        if(type.size()<7||type.compare(type.size()-6,6,"-state")!=0||type.rfind("music",0)==0||type=="resource-snapshot")return;
        std::string signature;
        for(const auto* field:{"error","catalogError","weatherError","materialStatus","loadStatus","status","enabled","running","mode","pendingRecovery"}) {
            const auto item=value.find(field);
            if(item==value.end())continue;
            if(item->is_string())signature+=std::string(" ")+field+"="+item->get<std::string>();
            else if(item->is_boolean())signature+=std::string(" ")+field+"="+(item->get<bool>()?"true":"false");
        }
        auto& last=tracedStates[type];
        if(signature.empty()||last==signature)return;
        last=signature;
        lume::platform::windows::diag::Log("state",type+signature);
    }
    nlohmann::json ModuleStates() {
        auto modules=nlohmann::json::object();
        for(const auto& snapshot:{clock.State(),countdown.State(),moments.State(),
            todayTodo.State(),dock.State(),desktopIcons.State(),
            taskbar.State(),wallpaper.State(),applicationSettings.State()}) {
            const auto value=nlohmann::json::parse(Utf8(snapshot),nullptr,false);
            if(value.is_object())modules[value.value("type",std::string("unknown"))]=value;
        }
        return modules;
    }
    void PostReportState(const nlohmann::json& state) {
        auto message=state;message["version"]=1;message["type"]="diagnostic-report-state";
        const auto wide=Wide(message.dump(-1,' ',false,nlohmann::json::error_handler_t::replace));
        if(!wide.empty())window.Post(wide);
    }
    // Module snapshots are captured on the UI thread before entering the job session.
    DiagnosticReportInput DiagnosticInput(const std::string& note) {
        DiagnosticReportInput input;
        input.dataDirectory=std::filesystem::u8path(options.applicationSettings.dataDirectory);
        input.logDirectory=lume::platform::windows::diag::Directory();
        wchar_t executable[MAX_PATH]{};
        if(GetModuleFileNameW(nullptr,executable,MAX_PATH))input.installDirectory=std::filesystem::path(executable).parent_path();
        input.version=lume::application_settings::CurrentVersion;
        input.note=note;
        input.modules=ModuleStates();
        return input;
    }
    void CreateReport(const std::string& note){StartDiagnosticJob(DiagnosticJob::Report,note);}
    void StartDiagnosticJob(DiagnosticJob kind,const std::string& note) {
        const bool page=kind!=DiagnosticJob::StartupCheck;
        if(diagnosticJobs.Running()){if(page)PostReportState({{"status","working"},{"action",JobAction(kind)}});return;}
        if(page)PostReportState({{"status","working"},{"action",JobAction(kind)}});
        if(diagnosticJobs.Start(kind,DiagnosticInput(note),thread)==DiagnosticJobSession::StartResult::ThreadFailed&&page)
            PostReportState({{"status","failed"},{"action",JobAction(kind)},{"error","DIAGNOSTIC_REPORT_THREAD"}});
    }
    static const char* JobAction(DiagnosticJob kind) {
        return kind==DiagnosticJob::Copy?"copy":kind==DiagnosticJob::Report?"create":"self-check";
    }
    static bool CopyText(const std::string& text) {
        const auto wide=Wide(text);
        if(wide.empty()||!OpenClipboard(nullptr))return false;
        bool copied=false;
        EmptyClipboard();
        if(const auto memory=GlobalAlloc(GMEM_MOVEABLE,(wide.size()+1)*sizeof(wchar_t))) {
            if(auto* target=static_cast<wchar_t*>(GlobalLock(memory))) {
                std::copy(wide.c_str(),wide.c_str()+wide.size()+1,target);GlobalUnlock(memory);
                copied=SetClipboardData(CF_UNICODETEXT,memory)!=nullptr;
            }
            if(!copied)GlobalFree(memory);
        }
        CloseClipboard();
        return copied;
    }
    void LogChecks(const std::vector<SelfCheck>& checks) {
        for(const auto& check:checks)
            lume::platform::windows::diag::Log("self-check",std::string(CheckStatusName(check.status))+" "+check.id+": "+check.detail);
    }
    // Startup: tell the user once about each new set of problems, not every boot.
    void NotifyChecks(const std::vector<SelfCheck>& checks) {
        const auto signature=SelfCheckSignature(checks);
        const auto folder=lume::platform::windows::diag::Directory();
        if(folder.empty())return;
        const auto file=folder/L"self-check-notified.txt";
        std::string previous;
        {std::ifstream in(file,std::ios::binary);previous.assign(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());}
        if(signature==previous)return;
        {std::ofstream out(file,std::ios::binary|std::ios::trunc);out<<signature;}
        if(signature.empty()||!diagnosticTray||options.verification||exiting)return;
        std::string titles;
        for(const auto& check:checks)if(check.status==CheckStatus::Problem)titles+=(titles.empty()?"":"、")+check.title;
        diagnosticTray->ShowNotice(L"Lume 自检发现问题",Wide("“"+titles+"”可能无法正常工作。点击查看原因和解决办法。"));
    }
    void DrainReport() {
        const auto result=diagnosticJobs.Drain();
        if(!result)return;
        switch(result->kind) {
        case DiagnosticJob::Report:
            if(!result->report.ok){PostReportState({{"status","failed"},{"action","create"},{"error",result->report.error}});return;}
            PostReportState({{"status","done"},{"action","create"},{"file",result->report.path.filename().u8string()}});
            // Show the zip selected in Explorer: the user only has to send it.
            if(PIDLIST_ABSOLUTE item=ILCreateFromPathW(result->report.path.c_str())){SHOpenFolderAndSelectItems(item,0,nullptr,0);ILFree(item);}
            return;
        case DiagnosticJob::Copy:
            if(CopyText(result->text))PostReportState({{"status","done"},{"action","copy"}});
            else PostReportState({{"status","failed"},{"action","copy"},{"error","DIAGNOSTIC_COPY_FAILED"}});
            return;
        case DiagnosticJob::Check:
            LogChecks(result->checks);
            PostReportState({{"status","done"},{"action","self-check"},{"checks",SelfChecksJson(result->checks)}});
            return;
        case DiagnosticJob::StartupCheck:
            LogChecks(result->checks);
            NotifyChecks(result->checks);
            return;
        }
    }
    void OpenLogFolder() {
        const auto folder=lume::platform::windows::diag::Directory();
        if(!folder.empty())ShellExecuteW(nullptr,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
    }
    void NotifyDiagnosticIssue() {
        if(!diagnostics::FeatureEnabled)return;
        if(options.verification||!diagnosticTray)return;
        const auto now=GetTickCount64();
        if(lastDiagnosticNotice&&now-lastDiagnosticNotice<300000)return;
        if(diagnosticTray->ShowDiagnosticNotice(applicationSettings.Preferences().language=="en"))
            lastDiagnosticNotice=now;
    }
    void PostDiagnosticsState() {
        if(!diagnostics::FeatureEnabled)return;
        if(exiting) return;
        auto state=diagnostics.Snapshot();
        state["version"]=1;
        state["type"]="diagnostics-state";
        state["generatedAt"]=static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
        const auto text=state.dump(-1,' ',true,nlohmann::json::error_handler_t::replace);
        const auto wide=Wide(text);
        if(wide.empty())return;
        window.Post(wide);
        const auto observer=options.onMessage;
        if(options.verification&&observer)observer(wide);
    }
    void ObserveNativeEffects() {
        if(!diagnostics::FeatureEnabled)return;
        if(exiting)return;
        const auto before=diagnostics.Snapshot();
        const auto dockMessage=Utf8(dock.State());
        const auto taskbarMessage=Utf8(taskbar.State());
        if(!dockMessage.empty())RecordDiagnosticMessage(dockMessage);
        if(!taskbarMessage.empty())RecordDiagnosticMessage(taskbarMessage);
        if(!dockMessage.empty()) {
            const auto dockState=nlohmann::json::parse(dockMessage,nullptr,false);
            const bool settled=dockState.is_object()&&dockState.value("enabled",false)&&
                dockState.value("loadStatus",std::string{})=="loaded"&&
                dockState.value("error",std::string{}).empty();
            if(settled&&!dockState.value("running",false)) {
                if(!dockNotRunningSince)dockNotRunningSince=GetTickCount64();
                if(GetTickCount64()-dockNotRunningSince>=10000) {
                    diagnostics.RecordMessage(diagnostics::Json{{"version",1},{"type","dock-state"},
                        {"module","dock"},{"action","observe"},{"status","degraded"},
                        {"error","dock-not-running"},{"expected","running"},{"actual","stopped"}});
                }
            } else dockNotRunningSince=0;
        }
        const auto after=diagnostics.Snapshot();
        const bool newEvent=LatestEventIdentity(before)!=LatestEventIdentity(after);
        const bool mismatchChanged=before.value("mismatches",nlohmann::json::array())!=
            after.value("mismatches",nlohmann::json::array());
        if(ready&&visible&&!exiting&&(newEvent||mismatchChanged))PostDiagnosticsState();
        if(newEvent&&!visible&&!exiting)NotifyDiagnosticIssue();
    }
    void Navigate(){
        if(!ready||!navigation)return;
        const auto page=*navigation;navigation.reset();
        if(page==ManagerPage::Home)return;
        if(page==ManagerPage::DynamicIsland){
            const auto section=std::exchange(islandSettingsSection,{});
            if(section.empty())Post(L"{\"version\":1,\"type\":\"navigate\",\"page\":\"dynamicIsland\"}");
            else Post(std::wstring(L"{\"version\":1,\"type\":\"navigate\",\"page\":\"dynamicIsland\",\"section\":\"")+Wide(section)+L"\"}");
            return;
        }
        if(page==ManagerPage::ApplicationSettings||page==ManagerPage::Account||page==ManagerPage::About) {
            const auto section=page==ManagerPage::About?L"about":
                openDiagnosticsOnNext?(diagnostics::FeatureEnabled?L"diagnostics":L"support"):L"general";
            openDiagnosticsOnNext=false;
            Post(std::wstring(L"{\"version\":1,\"type\":\"navigate\",\"page\":\"applicationSettings\",\"section\":\"")+
                section+L"\"}");return;
        }
        const wchar_t* name=page==ManagerPage::TodayTodo?L"todayTodo":page==ManagerPage::Countdown?L"countdown":page==ManagerPage::Moments?L"moments":page==ManagerPage::Icons?L"icons":page==ManagerPage::Taskbar?L"taskbar":page==ManagerPage::Dock?L"dock":L"clock";
        Post(std::wstring(L"{\"version\":1,\"type\":\"navigate\",\"page\":\"")+name+L"\"}");
    }
    void SetGamePreferences(const application_settings::Preferences& prefs) {
        gamePolicy.Configure(prefs.balancedMode,prefs.gamePrograms);
        window_layer::Refresh();
    }
    bool ObserveGame(const window_layer::Context& state) {
        if(exiting)return false;
        const bool idle=gamePolicy.Observe(state,GetTickCount64());
        wallpaper.SetGameIdle(idle);
        // Keep a manager visible on another screen usable. Only suspend a
        // covered manager, and wake it immediately on Alt+Tab.
        const HWND manager=window.Handle();
        RECT bounds{},front{};
        const bool covered=gamePolicy.InFront() && manager && IsWindowVisible(manager) &&
            GetWindowRect(manager,&bounds) && GetWindowRect(state.foreground,&front) && window_layer::Covers(front,bounds);
        if(desiredGameIdle!=idle || managerCovered!=covered) {
            desiredGameIdle=idle;managerCovered=covered;Wake();
        }
        return idle;
    }
    void DrainPendingWork(){
        if (!exiting && appliedGameIdle!=desiredGameIdle) {
            appliedGameIdle=desiredGameIdle;
            dock.SetGameIdle(appliedGameIdle);
        }
        if (!exiting) window.SetGameCovered(managerCovered);
        DrainMaterialCapturePermission();
        DrainReport();
    }
    void PostCurrentState(){
        if(!ready||exiting)return;
        Post(clock.State());
        Post(countdown.State());
        Post(moments.State());
        Post(todayTodo.State());
        Post(dock.State());
        Post(dynamicIsland.State());
        Post(dynamicIsland.NotificationsState());
        Post(glassSettings.State());
        Post(desktopIcons.State());
        Post(taskbar.State());
        const auto wallpaperState=wallpaper.State();
        if(!wallpaperState.empty())Post(wallpaperState);
        Post(homeCarousel.State());
        Post(applicationSettings.State());
        ReminderStatus();
        PostDiagnosticsState();
    }
    void Open(ManagerPage page){
        if(exiting)return;
        navigation=page;
        if(visible){window.Present();Navigate();}
        else {opening=true;Wake();}
    }
    void CloseManager(){materialPermission.Cancel();window.RequestClose();}
    void Exit(){
        if(exiting)return;
        exiting=true;materialPermission.Cancel();reminders.Shutdown();
        // WM_QUIT also unwinds a native editor, which reposts it to the page loop.
        if(window.Handle())window.RequestClose();else {awaitingQuit=true;PostQuitMessage(0);}
        Wake();
    }
    void Tray(TrayAction action){
        switch(action){case TrayAction::Exit:Exit();break;
        case TrayAction::OpenDiagnostics:openDiagnosticsOnNext=true;Open(ManagerPage::ApplicationSettings);break;
        case TrayAction::ExportDiagnostics:CreateReport({});break;
        case TrayAction::Open:Open(ManagerPage::Home);break;}
    }
    void Dispatch(ui::PageCommand command,bool permissionChecked=false,HWND source=nullptr){
        if(exiting)return;
        if(!permissionChecked&&materialPermission.Defer(command,source?source:window.Handle(),thread,options.verification,source))return;
        if(source&&(command==ui::PageCommand::TodayTodoLiquidGlass||command==ui::PageCommand::TodayTodoFrostedGlass||command==ui::PageCommand::TodayTodoSolid||command==ui::PageCommand::TodayTodoMaterialNone)){
            if(const auto message=todayTodo.HandleMaterialSelection(command,source)){Post(*message);Wake();}
            return;
        }
        if(command==ui::PageCommand::Ready){
            ready=true;dynamicIsland.SetToolsVisible(visible&&!exiting);PostCurrentState();
            if(!exiting)Navigate();
            return;
        }
        diagnosticOperations.Begin(command,[this]{return nlohmann::json::parse(taskbar.State()).value("revision",0ULL);});
        if(const auto clockMessage=clock.HandlePage(command,source)){Post(*clockMessage);Wake();}
        else if(const auto countdownMessage=countdown.HandlePage(command,source)){Post(*countdownMessage);Wake();}
        else if(const auto momentsMessage=moments.HandlePage(command,source)){Post(*momentsMessage);Wake();}
        else if(command==ui::PageCommand::TodayTodoColor){Post(todayTodo.EditColor(window.Handle()));Wake();}
        else if(const auto todayMessage=todayTodo.HandlePage(command)){Post(*todayMessage);Wake();}
        else if(const auto dockMessage=dock.HandlePage(command)){Post(*dockMessage);Wake();}
        else if(const auto islandMessage=dynamicIsland.HandlePage(command)){
            Post(*islandMessage);
            Wake();
        }
        else if(const auto iconsMessage=desktopIcons.HandlePage(command)){Post(*iconsMessage);Wake();}
        else if(const auto next=ui::TaskbarPreferencesForPage(command,taskbar.Preferences())) {
            taskbar.Apply(*next);Post(taskbar.State());Wake();
        }
    }
    int Run(){
        if(ran)return 1;
        ran=true;thread=GetCurrentThreadId();MSG queue{};PeekMessageW(&queue,nullptr,WM_USER,WM_USER,PM_NOREMOVE);
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(initialized))return 1;
        lume::platform::windows::desktop_level::Watcher desktopLevel;
        if(!options.verification) {
            SetGamePreferences(applicationSettings.Preferences());
            window_layer::balancedPolicy=[this](const auto& context){return ObserveGame(context);};
            desktopLevel.Start(instance, false);
        }
        lume::platform::windows::window_layer::observer=[](HWND window, auto kind, bool hidden){
            DWORD pid=0;const auto& state=lume::platform::windows::window_layer::context;
            GetWindowThreadProcessId(state.foreground,&pid);
            lume::platform::windows::diag::Log("window-policy", "role="+std::to_string(static_cast<int>(kind))+
                (hidden?" suppressed":" restored")+" foregroundPid="+std::to_string(pid)+
                " protectedDisplays="+std::to_string(state.allDisplays?-1:static_cast<int>(state.fullscreen.size()))+
                " topmost="+std::to_string((GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0)+
                " visible="+std::to_string(IsWindowVisible(window)!=FALSE));
        };
        lifecycle.Restore();
        if constexpr(diagnostics::FeatureEnabled)for(const auto& snapshot:{clock.State(),countdown.State(),moments.State(),
            todayTodo.State(),dock.State(),desktopIcons.State(),
            taskbar.State(),wallpaper.State(),applicationSettings.State()})
            RecordDiagnosticMessage(Utf8(snapshot));
        reminders.UpdateAppearance(Appearance());remindersStarted=true;reminders.Start();
        ApplicationTray tray;
        const bool trayAvailable=tray.Create(instance,[this](TrayAction action){Tray(action);},
            {},
            diagnostics::FeatureEnabled?std::function<void()>([this]{ObserveNativeEffects();}):std::function<void()>{});
        diagnosticTray=trayAvailable?&tray:nullptr;
        if(trayAvailable&&!options.verification)lume::platform::windows::diag::StartHangWatch(tray.Window());
        if(trayAvailable&&!options.verification)StartDiagnosticJob(DiagnosticJob::StartupCheck,{});
        int result=0;
        bool showManager=!options.startHidden||opening;
        do {
            if(showManager) {
                opening=false;visible=true;ready=false;dock.Refresh();
                window.SetInterfaceScale(applicationSettings.Preferences().interfaceScale);
                result=window.Run(instance,[this](ui::PageCommand command){Dispatch(command);return std::wstring{};},options.verification,options.readyScript);
                visible=false;ready=false;dynamicIsland.SetToolsVisible(false);dynamicIsland.ReleasePreview();dock.Refresh();
                ui::WallpaperPageCommand releasePreview;releasePreview.action=ui::WallpaperAction::EndPreview;
                wallpaper.HandlePage(releasePreview);
            }
            if(const auto directory=lume::platform::windows::diag::Directory();!directory.empty())
                lume::platform::windows::ui_stall::SetLogPath((directory/L"launchpad-frames.log").wstring());
            while((!exiting||awaitingQuit)&&!opening&&(options.startHidden||lifecycle.HasWork())&&trayAvailable){
                MSG message{};const int got=GetMessageW(&message,nullptr,0,0);
                if(got<=0){exiting=true;awaitingQuit=false;break;}
                if(message.message==lume::window_ids::ShellWakeMessage){DrainPendingWork();continue;}
                TranslateMessage(&message);lume::platform::windows::ui_stall::Run(message);
            }
            showManager=opening;
        }while(!exiting&&opening);
        window_layer::balancedPolicy={};
        todos->SetChanged({});
        if(!lifecycle.Shutdown())result=1;
        diagnosticTray=nullptr;thread=0;CoUninitialize();return result;
    }
    HINSTANCE instance;
    DesktopApplicationOptions options;
    GlassSettingsSession glassSettings{options.glassSettingsPath};
    LocalSettingsFileStore files;
    diagnostics::Collector diagnostics;
    DiagnosticOperations diagnosticOperations{diagnostics};
    settings::JsonSettingsCodec codec;
    settings::SettingsStore store{files,codec};
    settings::SettingsSnapshot preferences;
    WidgetInstances<ClockSession> clock;
    std::shared_ptr<TodoSession> todos;
    TodayTodoSession todayTodo;
    WidgetInstances<CountdownSession> countdown;
    WidgetInstances<MomentsSession> moments;
    DockSession dock;
    platform::windows::SystemMediaSession systemMedia;
    ExternalLyrics externalLyrics;
    std::string dockCoverKey;
    std::shared_ptr<const platform::windows::WidgetBitmap> dockCover;
    DynamicIslandSession dynamicIsland;
    lume::platform::windows::TodoSheetWindow islandEditor;
    IslandTodoAdapter islandTodos{todos};
    TodoBoard todoBoard{todos.get(),[this](const std::string& id,calendar::Date day){OpenIslandTodoEditor(id,day);}};
    DesktopIconsSession desktopIcons;
    TaskbarSession taskbar;
    ApplicationSettingsSession applicationSettings;
    WallpaperSession wallpaper;
    HomeCarouselStore homeCarousel;
    LocalReminderRuntime reminders;
    WebViewPageWindow window;
    std::optional<ManagerPage> navigation;
    ApplicationTray* diagnosticTray=nullptr;
    ULONGLONG lastDiagnosticNotice=0;
    bool openDiagnosticsOnNext=false;
    ULONGLONG dockNotRunningSince=0;
    std::string islandSettingsSection;
    DWORD thread=0;
    MaterialCapturePermissionSession materialPermission;
    BalancedGamePolicy gamePolicy;
    bool desiredGameIdle=false,appliedGameIdle=false,managerCovered=false;
    bool visible=false,ready=false,opening=false,exiting=false,ran=false,awaitingQuit=false,remindersStarted=false;
    std::map<std::string,std::string> tracedStates;
    DiagnosticJobSession diagnosticJobs;
    DesktopServiceLifecycle lifecycle;
};
DesktopApplication::DesktopApplication(HINSTANCE instance,DesktopApplicationOptions options):state_(std::make_unique<State>(instance,std::move(options))){}
DesktopApplication::~DesktopApplication()=default;
int DesktopApplication::Run(){return state_->Run();}
void DesktopApplication::Dispatch(ui::PageCommand command){state_->Dispatch(command);}
void DesktopApplication::Open(ManagerPage page){state_->Open(page);}
void DesktopApplication::CloseManager(){state_->CloseManager();}
void DesktopApplication::Exit(){state_->Exit();}
void DesktopApplication::OnTray(TrayAction action){state_->Tray(action);}
bool DesktopApplication::ClockRunning()const{return state_->clock->Running();}
bool DesktopApplication::CalendarRunning()const{return false;}
HWND DesktopApplication::CalendarHandle()const{return nullptr;}
HWND DesktopApplication::ManagerHandle()const{return state_->window.Handle();}
bool DesktopApplication::ManagerReady()const{return state_->ready&&state_->window.Handle();}
}
int RunDesktopApplication(HINSTANCE instance){
    const auto launch=lume::platform::windows::CurrentShellLaunch();
    if(launch.kind==lume::platform::windows::ShellLaunchKind::Invalid)return 2;
    HANDLE singleton=CreateMutexW(nullptr,TRUE,L"Local\\LumeCustomShell1021");
    if(!singleton)return 1;
    if(GetLastError()==ERROR_ALREADY_EXISTS){
        HWND existing=FindWindowW(lume::window_ids::TrayClass,nullptr);
        if(existing&&launch.kind!=lume::platform::windows::ShellLaunchKind::TrayOnly)PostMessageW(existing,lume::window_ids::TrayOpenMessage,0,0);
        CloseHandle(singleton);return 0;
    }
    lume::shell::DesktopApplicationOptions options;
    std::string dataMoveError;
    lume::platform::windows::ApplyPendingDataMove(dataMoveError);
    if(const auto dataRoot=lume::platform::windows::GetUserDataRootPath();!dataRoot.empty())
        lume::platform::windows::diag::Initialize(std::filesystem::u8path(dataRoot)/L"Diagnostics");
    lume::platform::windows::diag::InstallCrashHandler();
    lume::platform::windows::diag::Log("app",std::string("Lume ")+lume::application_settings::CurrentVersion+" started"+
        (launch.kind==lume::platform::windows::ShellLaunchKind::TrayOnly?" at sign-in (tray only)":"")+", pid "+std::to_string(GetCurrentProcessId()));
    std::thread([]{
        try {
            const auto system=lume::shell::DescribeSystem();
            lume::platform::windows::diag::Log("app","environment "+nlohmann::json{{"windows",system["windows"]},{"gpus",system["hardware"]["gpus"]},
                {"displays",system["displays"]},{"appearance",system["appearance"]},{"shell",system["shell"]}}.dump(-1,' ',false,nlohmann::json::error_handler_t::replace));
        } catch(...) {}
    }).detach();
    options.startHidden=launch.kind==lume::platform::windows::ShellLaunchKind::TrayOnly;
    options.radialVisible=false;
    options.notesVisible=false;
    options.minimizeVisible=false;
    options.uiAssetsDirectory=lume::platform::windows::GetCustomUiAssetsRootPath();
    options.applicationSettings.preferencesPath=lume::platform::windows::GetApplicationSettingsPath();
    options.applicationSettings.dataDirectory=lume::platform::windows::GetUserDataRootPath();
    options.applicationSettings.uiAssetsDirectory=options.uiAssetsDirectory;
    options.applicationSettings.setDataDirectory=[](const std::string& chosen){
        return lume::platform::windows::SetDataDirectoryChoice(chosen);
    };
    options.applicationSettings.wallpaperDirectory=[](const std::string& preferred){
        return lume::platform::windows::GetWallpaperRootPath(preferred);
    };
    options.diagnosticsPath=lume::platform::windows::GetDiagnosticsPath();
    if(!options.applicationSettings.preferencesPath.empty())
        options.glassSettingsPath=(std::filesystem::u8path(options.applicationSettings.preferencesPath).parent_path()/L"glass-settings.json").u8string();
    options.clockPreferencesPath=lume::platform::windows::GetUiPreferencesPath();
    options.calendarPreferencesPath=lume::platform::windows::GetCalendarPreferencesPath();
    options.countdownPreferencesPath=lume::platform::windows::GetCountdownPreferencesPath();
    options.momentsPreferencesPath=lume::platform::windows::GetMomentsPreferencesPath();
    options.todayTodoPreferencesPath=lume::platform::windows::GetTodayTodoPreferencesPath();
    options.dock.preferencesPath=lume::platform::windows::GetDockPreferencesPath();
    options.dynamicIslandPreferencesPath=lume::platform::windows::GetDynamicIslandPreferencesPath();
    options.desktopIconsPreferencesPath=lume::platform::windows::GetDesktopIconsPreferencesPath();
    options.taskbarPaths.stateFile=lume::platform::windows::GetTaskbarPreferencesPath();
    if(!options.taskbarPaths.stateFile.empty())
        options.taskbarPaths.cacheRoot=std::filesystem::u8path(options.taskbarPaths.stateFile).parent_path()/L"native-taskbar-runtime";
    std::wstring executable(32768,L'\0');
    const auto executableLength=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));
    if(executableLength&&executableLength<executable.size()) {
        executable.resize(executableLength);
        options.taskbarPaths.payloadRoot=std::filesystem::path(executable).parent_path()/L"taskbar-runtime";
        options.wallpaperOptions.executable=(std::filesystem::path(executable).parent_path()/L"wallpaper-runtime"/L"mpv.exe").wstring();
    }
    options.taskbarPaths.allowSystemEffects=true;
    std::string wallpaperDirectory;
    if(!options.applicationSettings.preferencesPath.empty()){
        lume::platform::windows::LocalSettingsFileStore settingsFile;
        std::string bytes;
        if(settingsFile.Read(options.applicationSettings.preferencesPath,bytes)){
            const auto decoded=lume::application_settings::DecodePreferences(bytes);
            if(decoded.error.empty())wallpaperDirectory=decoded.preferences.wallpaperDirectory;
        }
    }
    options.wallpaperOptions.root=lume::platform::windows::GetWallpaperRootPath(wallpaperDirectory);
    int result=1;
    {lume::shell::DesktopApplication app(instance,std::move(options));result=app.Run();}
    lume::platform::windows::diag::Log("app","exited, code "+std::to_string(result));
    ReleaseMutex(singleton);CloseHandle(singleton);return result;
}
