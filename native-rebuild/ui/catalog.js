import { t } from "./localization.js";

export const modules = [
  {
    id: "taskbar",
    title: "任务栏美化",
    description: "任务栏透明",
    toggle: true,
  },
  {
    id: "icons",
    title: "图标隐藏",
    description: "双击桌面隐藏图标",
    toggle: true,
  },
  {
    id: "minimize",
    title: "macOS 最小化动画",
    description: "窗口流畅缩小",
    toggle: true,
    hidden: true, // Temporarily keep the feature and preferences, but omit its entry.
  },
  {
    id: "dock",
    title: "Dock栏美化",
    description: "启动台与常用应用",
    toggle: true,
  },
  {
    id: "dynamicIsland",
    title: "灵动岛",
    description: "媒体播放、待办、时间与通知控制",
    toggle: true,
  },
  {
    id: "radial",
    title: "轮盘菜单",
    description: "快速使用截图等桌面工具",
    toggle: true,
    hidden: true, // Temporarily keep the feature and preferences, but omit its entry.
  },
  {
    id: "widgets",
    title: "桌面组件",
    description: "时间、待办清单、时光与倒数日",
  },
];
export const widgets = [
  {
    id: "clock",
    title: "时间",
    description:
      "在桌面显示时间，提供样式一、样式二、样式三三种样式。",
  },
  {id:"todayTodo",title:"待办清单",description:"在桌面管理今日待办，支持勾选、编辑和删除。"},
  { id: "moments", title: "时光", description: "把自己的照片和视频放在桌面上，多个时轮流显示。" },
  { id: "countdown", title: "倒数日", description: "倒数到一个日子，或从一个日子起正数：节日、生日、纪念日。" },
  {
    id: "notes",
    title: "便签",
    description: "双击桌面便签直接编辑，在设置中统一管理笔记。",
    hidden: true,
  },
];

const englishItems = {
  todayTodo:["Today’s tasks","Manage today’s tasks on your desktop: complete, edit or delete them."],
  taskbar: ["Taskbar appearance", "Transparent taskbar"],
  icons: ["Icon hiding", "Double-click the desktop to hide icons"],
  minimize: ["macOS minimize animation", "Smooth window minimizing"],
  dock: ["Dock", "Launchpad and favourite apps"],
  dynamicIsland: ["Dynamic Island", "Media controls, tasks, clock and notifications"],
  radial: ["Radial menu", "Quick access to screenshot and desktop tools"],
  widgets: ["Desktop widgets", "Clock, today’s tasks, moments and countdown"],
  notes: ["Notes", "Show a sticky note on your desktop; open it to write and manage Markdown notes."],
  clock: ["Clock", "Display the time on your desktop in three styles: Style 1, Style 2 and Style 3."],
  calendar: ["Calendar", "Display a monthly calendar on your desktop with today highlighted."],
  weather: ["Weather", "Display current weather on your desktop."],
  almanac: ["Almanac", "Display the lunar calendar and daily auspicious and inauspicious activities."],
  performance: ["Performance", "View CPU, GPU, memory and network status on your desktop."],
  music: ["Music", "Display the current Lume Music track and progress, with playback and track controls."],
  pomodoro: ["Tomato timer", "Time your work with focus sessions, short breaks and long breaks."],
  moments: ["Moments", "Put your own photos and videos on the desktop; several take turns."],
  countdown: ["Countdown", "Count down to a day or up from one: a holiday, a birthday, an anniversary."],
  spectrum: ["Audio spectrum", "Show a colourful audio spectrum of whatever your computer is playing."],
  organizer: ["Icon organizer", "Organize shortcuts, files and folders on your desktop."],
};

// Translate only built-in catalog entries. Search and host/user records stay untouched.
export function localizedItem(item) {
  const original = [...modules, ...widgets].find(entry => entry.id === item.id);
  const english = englishItems[item.id];
  if (!original || !english || item.title !== original.title || item.description !== original.description) return item;
  return { ...item, title: t(item.title, english[0]), description: t(item.description, english[1]) };
}
