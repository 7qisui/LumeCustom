import { GEAR_ICON_PATH } from "./icons.js";
import {localizeChinese} from './localization.js';
const icon = (path) =>
  `<svg class="svg-inline--fa" viewBox="0 0 512 512" aria-hidden="true"><path fill="currentColor" d="${path}"/></svg>`;
const labels={
  'zh-CN':{settings:'设置',minimize:'最小化',maximize:'全屏',restore:'还原',close:'关闭'},
  en:{settings:'Settings',minimize:'Minimize',maximize:'Fullscreen',restore:'Restore',close:'Close'},
};
labels['zh-TW']=Object.fromEntries(Object.entries(labels['zh-CN']).map(([key,value])=>[
  key,localizeChinese(value,'zh-TW'),
]));

/**
 * update(fullscreen) 保持旧接口；setSurface('music'|'panel') 更新共享入口。
 * updateAccount(snapshot) 只接受公开确认快照；setLanguage('zh-CN'|'en')。
 * onSettings(section) 负责主页面导航；onMusic() 负责打开音乐页；onLogin/onLogout 若提供则替代默认 bridge.account 调用，
 * 应同步返回 true/false（可直接传账号控制器 login/logout），不得重复发送。取消始终经 bridge。
 * setAccountBusy(boolean) 接收组合层传入的账号忙碌状态，不读取其他组件的 DOM。
 * 不主动订阅快照；dispose() 幂等释放文档/窗口事件及 DOM。
 */
export function mountTitlebar(host, bridge, unavailable=()=>{}, callbacks={}) {
  const doc=host.ownerDocument,win=doc.defaultView;
  host.innerHTML = `<div data-lume-shared-titlebar data-visible="true"><div class="lume-titlebar__drag"></div><div class="lume-titlebar__controls">
    <button type="button" class="lume-titlebar__button lume-titlebar__launcher" data-titlebar-settings>${icon(GEAR_ICON_PATH)}</button>${[
    ["minimize", "最小化", "\uE921"],
    ["maximize", "全屏", "\uE922"],
    ["close", "关闭", "\uE8BB"],
  ]
    .map(
      ([action, label, glyph]) =>
        `<button type="button" class="lume-titlebar__button lume-titlebar__window lume-titlebar__${action}" data-window="${action}" aria-label="${label}"><span class="lume-titlebar__window-glyph" aria-hidden="true">${glyph}</span></button>`,
    )
    .join("")}</div></div>`;
  const root=host.firstElementChild,$=selector=>root.querySelector(selector);
  let fullscreen=false,immersive=false,hovered=false,disposed=false,language='zh-CN';
  const listeners=[];
  const listen=(target,type,fn)=>{target.addEventListener(type,fn);listeners.push(()=>target.removeEventListener(type,fn));};
  const visible = () => {
    if(disposed)return;
    let keyboard=false;try{keyboard=!!root.querySelector(':focus-visible');}catch{keyboard=root.contains(doc.activeElement);}
    const show = (!fullscreen && !immersive) || hovered || keyboard;
    root.dataset.visible = String(show);
    root.querySelectorAll('.lume-titlebar__button').forEach(b=>{b.tabIndex=show?0:-1;});
  };
  function sync() {
    if(disposed)return;
    const t=labels[language] || labels['zh-CN'];
    root.lang=language;
    for(const [selector,key] of [['[data-titlebar-settings]','settings'],
      ['[data-window="minimize"]','minimize'],['[data-window="maximize"]',fullscreen?'restore':'maximize'],['[data-window="close"]','close']]) {
      $(selector).title=t[key];$(selector).setAttribute('aria-label',t[key]);
    }
    $('[data-window="maximize"] span').textContent=fullscreen?'\uE923':'\uE922';
    visible();
  }
  listen(host,"pointerenter",()=>{hovered=true;visible();});
  listen(host,"pointerleave",()=>{hovered=false;visible();});
  listen(root,'focusin',visible);
  listen(root,'focusout',()=>{
    queueMicrotask(()=>{
      if(disposed)return;
      visible();
    });
  });
  listen(root,"click", (event) => {
    const button = event.target.closest("button");
    if (!button || !root.contains(button) || button.closest('[hidden]') || button.disabled || button.getAttribute('aria-disabled')==='true') return;
    if(button.hasAttribute('data-titlebar-settings')) {
      if(callbacks.onSettings)callbacks.onSettings('general');else unavailable(labels[language].settings);
    } else if(button.dataset.window) {bridge?.send?.("window", button.dataset.window);}
  });
  listen($('.lume-titlebar__drag'),"pointerdown",(event) => {
      if (event.button === 0 && !fullscreen) {
        event.preventDefault();
        bridge?.send?.("window", "drag");
      }
  });
  listen(doc,'keydown',event=>{
    if(event.key==='F6' && fullscreen && !root.contains(doc.activeElement)) {
      const target=[...root.querySelectorAll('.lume-titlebar__button')].find(button=>!button.disabled);
      if(target){event.preventDefault();target.focus({preventScroll:true});visible();}
    }
  });
  listen(doc,'mousemove',event=>{
    if(!fullscreen)return;
    const rect=root.getBoundingClientRect();
    hovered=event.clientX>=rect.left && event.clientX<=rect.right && event.clientY>=rect.top && event.clientY<=rect.bottom;
    visible();
  });
  listen(win,'blur',()=>{hovered=false;visible();});
  sync();
  return {
    update(expanded) {
      if(disposed)return;
      fullscreen=!!expanded;sync();
    },
    setSurface() {},
    setImmersive(value) {if(disposed)return;immersive=!!value;visible();},
    updateAccount() {return false;},
    setLanguage(value) {if(disposed)return;language=['en','zh-TW'].includes(value)?value:'zh-CN';sync();},
    setAccountBusy() {},
    dispose() {
      if(disposed)return;
      disposed=true;
      listeners.forEach(remove=>remove());root.remove();
    },
  };
}
