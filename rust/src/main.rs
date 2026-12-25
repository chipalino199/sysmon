#![cfg_attr(windows, windows_subsystem = "windows")]
//! SysMon 3.0 — Rust-порт: мониторинг, диагностика и администрирование компьютера.
//! Фронтенд перенесён с C++/WinAPI/GDI+ максимально близко: та же чёрно-белая пиксельная
//! компоновка, шрифты Press Start 2P и Handjet, карточки, кольца, вкладки, модальные окна.
//! Добавлены: температура CPU на главном экране, плавные графики, новый дизайн HTML-отчёта,
//! переработанные настройки оверлея с живым предпросмотром.

mod monitor;
mod report;
mod settings;
mod theme;

use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::{self, Receiver, Sender};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use eframe::egui::{self, Color32, CursorIcon, Painter, Pos2, Rect, Sense, Shape, Stroke, Ui};
use egui::{pos2, vec2};

use monitor::{diagnose, Diagnosis, ProcInfo, Snapshot};
use settings::{OverlaySettings, Settings, OVERLAY_NAMES, OVERLAY_UNITS, ZOOMS};
use theme::{
    alpha, card as draw_card, lerp_theme, logo_mark, mix, pixel_circle, status_chip, text, text_w,
    text_wrap, wrap_h, Theme, DARK, LIGHT,
};

const APP_VER: &str = "3.0";
const HISTORY_MAX: usize = 90;

// =====================================================================
//  КНОПКИ И СОСТОЯНИЕ
// =====================================================================
#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
enum Btn {
    Theme,
    About,
    Report,
    Clean,
    Kill,
    Refresh,
    Zoom,
    Overlay,
    ModalOk,
    ModalCancel,
    Tab(usize),
}

#[derive(Clone, Debug)]
enum Modal {
    About,
    Kill {
        pid: u32,
        name: String,
    },
    Clean {
        count: usize,
        bytes: u64,
        path: String,
    },
    Overlay,
}

#[derive(Clone, Debug)]
enum AppEvent {
    CleanScanned {
        count: usize,
        bytes: u64,
        path: String,
    },
    CleanDone {
        count: usize,
        bytes: u64,
    },
}

#[derive(Clone, Debug)]
enum Action {
    Btn(Btn),
    Row(usize),
    AutoToggle(usize),
    OverlayToggleEnabled,
    OverlayMetric(usize),
    OverlayGraphs,
    OverlayCompact,
    OverlayLabels,
    OverlayCorner(u8),
    OverlaySize(u8),
    OverlayPeriod(u16),
    OverlayOpacity(u8),
    OverlayReset,
    OverlayClose,
}

struct Layout {
    w: f32,
    h: f32,
    s: f32,
    compact: bool,
    head: Rect,
    gauge: [Rect; 4],
    score: Rect,
    chart: Rect,
    procs: Rect,
    adv: Rect,
    foot: Rect,
    tabs: [Rect; 3],
    btn_theme: Rect,
    btn_about: Rect,
    btn_report: Rect,
    btn_clean: Rect,
    btn_zoom: Rect,
    btn_ovl: Rect,
    btn_kill: Rect,
    btn_refresh: Rect,
    phead: Rect,
    plist: Rect,
    row_h: f32,
}

fn compute_scale(w: f32, h: f32, zoom: i32) -> f32 {
    if w <= 0.0 || h <= 0.0 {
        return 1.0;
    }
    let fit = (w / 1160.0).min(h / 660.0);
    let z = if zoom > 0 {
        zoom as f32 / 100.0
    } else {
        (fit * 0.96).min(1.9)
    };
    let z = z.min(fit.max(0.75)).max(0.75);
    ((z * 20.0 + 0.5).floor() / 20.0).max(0.5)
}

impl Layout {
    fn compute(w: f32, h: f32, zoom: i32) -> Self {
        let s = compute_scale(w, h, zoom);
        let m = 22.0 * s;
        let gp = 14.0 * s;
        let compact = h < 640.0 * s;
        let head_h = if compact { 62.0 * s } else { 72.0 * s };
        let mut gauge_h = if compact { 128.0 * s } else { 150.0 * s };
        let mut h2 = if compact { 150.0 * s } else { 172.0 * s };
        let foot_h = 26.0 * s;
        let surplus = h - (head_h + gauge_h + gp + h2 + gp + foot_h + 4.0 * s) - 230.0 * s;
        if surplus > 0.0 {
            gauge_h += (surplus * 0.12).min(40.0 * s);
            h2 += (surplus * 0.50).min(240.0 * s);
        }
        let head = Rect::from_min_size(pos2(0.0, 0.0), vec2(w, head_h));
        let y = head_h;
        let cw = (w - 2.0 * m - 3.0 * gp) / 4.0;
        let mut gauge = [Rect::ZERO; 4];
        for i in 0..4 {
            gauge[i] = Rect::from_min_size(pos2(m + i as f32 * (cw + gp), y), vec2(cw, gauge_h));
        }
        let y = y + gauge_h + gp;
        let sw = (300.0 * s).max((w - 2.0 * m - gp) * 0.34);
        let score = Rect::from_min_size(pos2(m, y), vec2(sw, h2));
        let chart = Rect::from_min_size(pos2(m + sw + gp, y), vec2(w - 2.0 * m - sw - gp, h2));
        let y = y + h2 + gp;
        let mut h3 = (h - foot_h) - y - 4.0 * s;
        if h3 < 150.0 * s {
            h3 = 150.0 * s;
        }
        let pw = (w - 2.0 * m - gp) * 0.58;
        let procs = Rect::from_min_size(pos2(m, y), vec2(pw, h3));
        let adv = Rect::from_min_size(pos2(m + pw + gp, y), vec2(w - 2.0 * m - pw - gp, h3));
        let foot = Rect::from_min_size(pos2(0.0, h - foot_h), vec2(w, foot_h));
        let k = ((adv.width() - 36.0 * s) / (300.0 * s)).min(1.0);
        let wd = [80.0 * s * k, 94.0 * s * k, 118.0 * s * k];
        let mut tx = adv.left() + 14.0 * s;
        let mut tabs = [Rect::ZERO; 3];
        for i in 0..3 {
            tabs[i] = Rect::from_min_size(pos2(tx, adv.top() + 10.0 * s), vec2(wd[i], 30.0 * s));
            tx += wd[i] + 4.0 * s;
        }
        let bh = 36.0 * s;
        let by = (head_h - bh) / 2.0;
        let mut xr = w - m;
        let btn_theme = Rect::from_min_size(
            pos2(xr - 56.0 * s, (head_h - 30.0 * s) / 2.0),
            vec2(56.0 * s, 30.0 * s),
        );
        xr -= 56.0 * s + 14.0 * s;
        let btn_about = Rect::from_min_size(pos2(xr - 110.0 * s, by), vec2(110.0 * s, bh));
        xr -= 110.0 * s + 10.0 * s;
        let btn_report = Rect::from_min_size(pos2(xr - 104.0 * s, by), vec2(104.0 * s, bh));
        xr -= 104.0 * s + 10.0 * s;
        let btn_clean = Rect::from_min_size(pos2(xr - 132.0 * s, by), vec2(132.0 * s, bh));
        xr -= 132.0 * s + 10.0 * s;
        let btn_zoom = Rect::from_min_size(pos2(xr - 124.0 * s, by), vec2(124.0 * s, bh));
        xr -= 124.0 * s + 10.0 * s;
        let btn_ovl = Rect::from_min_size(pos2(xr - 96.0 * s, by), vec2(96.0 * s, bh));
        let btn_kill = Rect::from_min_size(
            pos2(procs.right() - 16.0 * s - 112.0 * s, procs.top() + 10.0 * s),
            vec2(112.0 * s, 32.0 * s),
        );
        let btn_refresh = Rect::from_min_size(
            pos2(btn_kill.left() - 8.0 * s - 32.0 * s, procs.top() + 10.0 * s),
            vec2(32.0 * s, 32.0 * s),
        );
        let phead = Rect::from_min_size(
            pos2(procs.left() + 16.0 * s, procs.top() + 52.0 * s),
            vec2(procs.width() - 32.0 * s, 24.0 * s),
        );
        let plist = Rect::from_min_size(
            pos2(procs.left(), phead.bottom() + 2.0 * s),
            vec2(procs.width(), procs.bottom() - phead.bottom() - 10.0 * s),
        );
        Self {
            w,
            h,
            s,
            compact,
            head,
            gauge,
            score,
            chart,
            procs,
            adv,
            foot,
            tabs,
            btn_theme,
            btn_about,
            btn_report,
            btn_clean,
            btn_zoom,
            btn_ovl,
            btn_kill,
            btn_refresh,
            phead,
            plist,
            row_h: 32.0 * s,
        }
    }
    fn btn_rect(&self, b: Btn) -> Rect {
        match b {
            Btn::Theme => self.btn_theme,
            Btn::About => self.btn_about,
            Btn::Report => self.btn_report,
            Btn::Clean => self.btn_clean,
            Btn::Kill => self.btn_kill,
            Btn::Refresh => self.btn_refresh,
            Btn::Zoom => self.btn_zoom,
            Btn::Overlay => self.btn_ovl,
            _ => Rect::ZERO,
        }
    }
}

struct App {
    settings: Settings,
    shared: Arc<Mutex<Snapshot>>,
    stop: Arc<AtomicBool>,
    wake: Arc<AtomicBool>,
    tx: Sender<AppEvent>,
    rx: Receiver<AppEvent>,
    snap: Snapshot,
    diag: Diagnosis,
    last_version: u64,

    theme_v: f32,
    theme_t: f32,
    appear_t: f32,
    gauge_v: [f32; 4],
    gauge_t: [f32; 4],
    level_v: [f32; 4],
    level_t: [f32; 4],
    score_v: f32,
    score_t: f32,
    score_lvl_v: f32,
    score_lvl_t: f32,
    chart_shift: f32,
    tab_v: f32,
    tab_t: f32,
    adv_tab: usize,

    hist_all: [Vec<f64>; 4],
    sel_pid: Option<u32>,
    hover_row: Option<usize>,
    scroll_v: f32,
    scroll_t: f32,

    modal: Option<Modal>,
    modal_a: f32,
    toast_text: Option<String>,
    toast_start: Option<Instant>,
    pending: Vec<Action>,
    drag_opacity: bool,
}

fn push_hist(h: &mut Vec<f64>, v: f64) {
    h.push(v);
    if h.len() > HISTORY_MAX {
        h.remove(0);
    }
}

fn nice_dt(dt: f32) -> f32 {
    dt.clamp(0.001, 0.1)
}

fn smooth(cur: &mut f32, target: f32, dt: f32, speed: f32) -> bool {
    let d = target - *cur;
    if d.abs() < 0.002 {
        if *cur != target {
            *cur = target;
            return true;
        }
        false
    } else {
        *cur += d * (1.0 - (-speed * dt).exp());
        true
    }
}

impl App {
    fn new(cc: &eframe::CreationContext<'_>) -> Self {
        theme::setup_fonts(&cc.egui_ctx);
        let settings = Settings::load();
        let shared = Arc::new(Mutex::new(Snapshot::default()));
        let stop = Arc::new(AtomicBool::new(false));
        let wake = Arc::new(AtomicBool::new(false));
        monitor::start_worker(
            cc.egui_ctx.clone(),
            shared.clone(),
            stop.clone(),
            wake.clone(),
        );
        let (tx, rx) = mpsc::channel();
        let dark = settings.dark;
        let start_overlay = std::env::args().any(|a| a == "--overlay-settings");
        Self {
            settings,
            shared,
            stop,
            wake,
            tx,
            rx,
            snap: Snapshot::default(),
            diag: Diagnosis {
                score: 100,
                levels: [0; 4],
                advices: Vec::new(),
            },
            last_version: 0,
            theme_v: if dark { 1.0 } else { 0.0 },
            theme_t: if dark { 1.0 } else { 0.0 },
            appear_t: 0.0,
            gauge_v: [0.0; 4],
            gauge_t: [0.0; 4],
            level_v: [0.0; 4],
            level_t: [0.0; 4],
            score_v: 100.0,
            score_t: 100.0,
            score_lvl_v: 0.0,
            score_lvl_t: 0.0,
            chart_shift: 0.0,
            tab_v: 0.0,
            tab_t: 0.0,
            adv_tab: 0,
            hist_all: [Vec::new(), Vec::new(), Vec::new(), Vec::new()],
            sel_pid: None,
            hover_row: None,
            scroll_v: 0.0,
            scroll_t: 0.0,
            modal: if start_overlay {
                Some(Modal::Overlay)
            } else {
                None
            },
            modal_a: if start_overlay { 1.0 } else { 0.0 },
            toast_text: None,
            toast_start: None,
            pending: Vec::new(),
            drag_opacity: false,
        }
    }

    fn toast(&mut self, s: impl Into<String>) {
        self.toast_text = Some(s.into());
        self.toast_start = Some(Instant::now());
    }

    fn refresh_now(&self) {
        self.wake.store(true, Ordering::Relaxed);
    }

    fn theme(&self) -> Theme {
        lerp_theme(&LIGHT, &DARK, self.theme_v)
    }

    fn apply_snapshot(&mut self, snap: Snapshot) {
        if snap.version == self.last_version {
            return;
        }
        self.last_version = snap.version;
        self.diag = diagnose(&snap.metrics);
        let m = &snap.metrics;
        self.gauge_t = [m.cpu as f32, m.ram as f32, m.swap as f32, m.disk as f32];
        for i in 0..4 {
            self.level_t[i] = self.diag.levels[i] as f32;
            push_hist(&mut self.hist_all[i], self.gauge_t[i] as f64);
        }
        self.score_t = self.diag.score as f32;
        self.score_lvl_t = self.diag.level() as f32;
        self.chart_shift = if snap.version > 1 { 1.0 } else { 0.0 };
        if let Some(pid) = self.sel_pid {
            if !snap.procs.iter().any(|p| p.pid == pid) {
                self.sel_pid = None;
            }
        }
        self.snap = snap;
    }

    fn step_animations(&mut self, dt: f32) -> bool {
        let mut changed = false;
        for i in 0..4 {
            changed |= smooth(&mut self.gauge_v[i], self.gauge_t[i], dt, 9.0);
            changed |= smooth(&mut self.level_v[i], self.level_t[i], dt, 8.0);
        }
        changed |= smooth(&mut self.score_v, self.score_t, dt, 8.0);
        changed |= smooth(&mut self.score_lvl_v, self.score_lvl_t, dt, 8.0);
        changed |= smooth(&mut self.theme_v, self.theme_t, dt, 9.0);
        changed |= smooth(&mut self.tab_v, self.tab_t, dt, 14.0);
        changed |= smooth(&mut self.scroll_v, self.scroll_t, dt, 16.0);
        if self.chart_shift > 0.0 {
            self.chart_shift = (self.chart_shift - dt * 3.2).max(0.0);
            changed = true;
        }
        if self.appear_t < 1.0 {
            self.appear_t = (self.appear_t + dt * 2.4).min(1.0);
            changed = true;
        }
        if let Some(modal) = &self.modal {
            let target = if matches!(modal, Modal::Overlay) {
                1.0
            } else {
                1.0
            };
            changed |= smooth(&mut self.modal_a, target, dt, 14.0);
        } else if self.modal_a > 0.0 {
            self.modal_a = 0.0;
        }
        changed
    }

    fn process_events(&mut self) {
        while let Ok(ev) = self.rx.try_recv() {
            match ev {
                AppEvent::CleanScanned { count, bytes, path } => {
                    self.modal_a = 0.0;
                    if count == 0 {
                        self.toast("Временных файлов старше 7 дней нет");
                    } else {
                        self.modal = Some(Modal::Clean { count, bytes, path });
                    }
                }
                AppEvent::CleanDone { count, bytes } => {
                    self.toast(format!(
                        "Удалено файлов: {count}, освобождено {:.1} МБ",
                        bytes as f64 / 1_048_576.0
                    ));
                    self.refresh_now();
                }
            }
        }
    }

    fn start_kill(&mut self, pid: u32) {
        let Some(p) = monitor::find_proc(&self.snap, pid) else {
            self.toast("Выберите процесс в списке");
            return;
        };
        let own = std::process::id();
        if p.pid == 0 || p.pid == 1 || p.pid == 4 || p.pid == own {
            self.toast("Этот процесс завершать нельзя (системный или сама программа)");
            return;
        }
        self.modal_a = 0.0;
        self.modal = Some(Modal::Kill {
            pid: p.pid,
            name: p.name,
        });
    }

    fn ensure_row_visible(&mut self, plist_h: f32, idx: usize, layout_s: f32) {
        let row_h = 32.0 * layout_s;
        let top = idx as f32 * row_h;
        let bottom = top + row_h;
        let max_scroll = ((self.snap.procs.len() as f32) * row_h - plist_h).max(0.0);
        let mut t = self.scroll_t;
        if top < t {
            t = top;
        }
        if bottom > t + plist_h {
            t = bottom - plist_h;
        }
        self.scroll_t = t.clamp(0.0, max_scroll);
    }

    fn handle_action(&mut self, act: Action, ctx: &egui::Context, l: &Layout) {
        match act {
            Action::Btn(b) => match b {
                Btn::Theme => {
                    self.settings.dark = !self.settings.dark;
                    self.theme_t = if self.settings.dark { 1.0 } else { 0.0 };
                    let _ = self.settings.save();
                }
                Btn::Zoom => {
                    let n = ZOOMS.len();
                    let cur = ZOOMS
                        .iter()
                        .position(|z| *z == self.settings.zoom)
                        .unwrap_or(0);
                    self.settings.zoom = ZOOMS[(cur + 1) % n];
                    let _ = self.settings.save();
                }
                Btn::Overlay => {
                    self.modal_a = 0.0;
                    self.modal = Some(Modal::Overlay);
                }
                Btn::About => {
                    self.modal_a = 0.0;
                    self.modal = Some(Modal::About);
                }
                Btn::Clean => {
                    self.toast("Сканирую временные файлы…");
                    let root = std::env::temp_dir();
                    let cutoff = monitor::temp_cutoff();
                    let tx = self.tx.clone();
                    let ctx2 = ctx.clone();
                    std::thread::spawn(move || {
                        let (count, bytes) = monitor::clean_temp_dir(&root, cutoff, false);
                        let _ = tx.send(AppEvent::CleanScanned {
                            count,
                            bytes,
                            path: root.to_string_lossy().to_string(),
                        });
                        ctx2.request_repaint();
                    });
                }
                Btn::Report => {
                    let hist_cpu: Vec<f64> = self.hist_all[0].clone();
                    let hist_ram: Vec<f64> = self.hist_all[1].clone();
                    let hist_swap: Vec<f64> = self.hist_all[2].clone();
                    let hist_disk: Vec<f64> = self.hist_all[3].clone();
                    match report::generate(
                        &self.snap, &self.diag, &hist_cpu, &hist_ram, &hist_swap, &hist_disk,
                    ) {
                        Ok(files) => {
                            self.toast("Отчёт сохранён в «Документы/SysMon» (HTML + CSV)");
                            report::open_file(&files.html);
                            let _ = &files.csv;
                        }
                        Err(e) => self.toast(e),
                    }
                }
                Btn::Kill => {
                    if let Some(pid) = self.sel_pid {
                        self.start_kill(pid);
                    } else {
                        self.toast("Выберите процесс в списке");
                    }
                }
                Btn::Refresh => {
                    self.toast("Обновляю список процессов…");
                    self.refresh_now();
                }
                Btn::ModalOk => {
                    let m = self.modal.take();
                    match m {
                        Some(Modal::Kill { pid, name }) => {
                            match monitor::kill_process(pid, &name) {
                                Ok(msg) => self.toast(msg),
                                Err(msg) => self.toast(msg),
                            }
                            self.refresh_now();
                        }
                        Some(Modal::Clean { .. }) => {
                            self.toast("Удаляю файлы…");
                            let root = std::env::temp_dir();
                            let cutoff = monitor::temp_cutoff();
                            let tx = self.tx.clone();
                            let ctx2 = ctx.clone();
                            std::thread::spawn(move || {
                                let (count, bytes) = monitor::clean_temp_dir(&root, cutoff, true);
                                let _ = tx.send(AppEvent::CleanDone { count, bytes });
                                ctx2.request_repaint();
                            });
                        }
                        _ => {}
                    }
                }
                Btn::ModalCancel => {
                    self.modal = None;
                }
                Btn::Tab(i) => {
                    self.adv_tab = i;
                    self.tab_t = i as f32;
                }
            },
            Action::Row(idx) => {
                if let Some(p) = self.snap.procs.get(idx) {
                    self.sel_pid = Some(p.pid);
                }
            }
            Action::AutoToggle(idx) => {
                if let Some(item) = self.snap.autostart.get(idx).cloned() {
                    let want = !item.enabled;
                    if monitor::set_autostart_enabled(&item, want) {
                        self.toast(format!(
                            "{}: запуск {}",
                            item.name,
                            if want {
                                "включён"
                            } else {
                                "отключён"
                            }
                        ));
                        self.refresh_now();
                    } else {
                        self.toast("Не удалось изменить запись автозагрузки");
                    }
                }
            }
            Action::OverlayToggleEnabled => {
                self.settings.overlay.enabled = !self.settings.overlay.enabled;
                let _ = self.settings.save();
            }
            Action::OverlayMetric(i) => {
                if i < 12 {
                    self.settings.overlay.show[i] = !self.settings.overlay.show[i];
                    let _ = self.settings.save();
                }
            }
            Action::OverlayGraphs => {
                self.settings.overlay.graphs = !self.settings.overlay.graphs;
                let _ = self.settings.save();
            }
            Action::OverlayCompact => {
                self.settings.overlay.compact = !self.settings.overlay.compact;
                let _ = self.settings.save();
            }
            Action::OverlayLabels => {
                self.settings.overlay.labels = !self.settings.overlay.labels;
                let _ = self.settings.save();
            }
            Action::OverlayCorner(c) => {
                self.settings.overlay.corner = c & 3;
                let _ = self.settings.save();
            }
            Action::OverlaySize(z) => {
                self.settings.overlay.size = z.min(2);
                let _ = self.settings.save();
            }
            Action::OverlayPeriod(p) => {
                self.settings.overlay.period = p.clamp(500, 2000);
                let _ = self.settings.save();
            }
            Action::OverlayOpacity(o) => {
                self.settings.overlay.opacity = o.clamp(40, 100);
                let _ = self.settings.save();
            }
            Action::OverlayReset => {
                let enabled = self.settings.overlay.enabled;
                self.settings.overlay = OverlaySettings {
                    enabled,
                    ..OverlaySettings::default()
                };
                let _ = self.settings.save();
            }
            Action::OverlayClose => {
                let _ = self.settings.save();
                self.modal = None;
            }
        }
        let _ = l;
    }
}

// =====================================================================
//  ВСПОМОГАТЕЛЬНЫЕ ЭЛЕМЕНТЫ ОТРИСОВКИ
// =====================================================================
fn draw_button(
    p: &Painter,
    t: &Theme,
    r: Rect,
    label: &str,
    style: u8,
    enabled: bool,
    hovered: bool,
    pressed: bool,
    scale: f32,
) {
    if r.width() <= 0.0 {
        return;
    }
    let inset = if pressed { 1.5 * scale } else { 0.0 };
    let shift = if hovered && !pressed {
        1.0 * scale
    } else {
        0.0
    };
    let rr = Rect::from_min_max(
        pos2(r.left() + inset, r.top() + inset - shift),
        pos2(r.right() - inset, r.bottom() - inset),
    );
    let al = if enabled { 1.0 } else { 0.38 };
    let (fill_c, txt_c, border) = match style {
        0 => (
            alpha(mix(t.accent, t.bg, if hovered { 0.18 } else { 0.0 }), al),
            alpha(t.bg, al),
            None,
        ),
        2 => (
            alpha(mix(t.bad, t.bg, if hovered { 0.18 } else { 0.0 }), al),
            alpha(t.bg, al),
            None,
        ),
        _ => (
            alpha(mix(t.card2, t.dim, if hovered { 0.15 } else { 0.0 }), al),
            alpha(t.text, al),
            Some(alpha(
                mix(t.line, t.accent, if hovered { 0.6 } else { 0.0 }),
                al,
            )),
        ),
    };
    p.rect_filled(rr, 11.0 * scale, fill_c);
    if let Some(bc) = border {
        p.rect_stroke(rr, 11.0 * scale, Stroke::new(1.0_f32, bc));
    }
    text(p, label, rr, 13.0 * scale, true, txt_c, 1, scale);
}

fn draw_theme_switch(p: &Painter, t: &Theme, r: Rect, tval: f32, hovered: bool, scale: f32) {
    let track = mix(
        mix(
            Color32::from_rgb(0xCC, 0xCC, 0xCC),
            Color32::from_rgb(0x33, 0x33, 0x33),
            tval,
        ),
        t.accent,
        if hovered { 0.18 } else { 0.0 },
    );
    p.rect_filled(r, r.height() / 2.0, track);
    let kr = r.height() / 2.0 - 3.5 * scale;
    let kx = r.left() + r.height() / 2.0 + tval * (r.width() - r.height());
    let ky = r.center().y;
    pixel_circle(p, pos2(kx, ky), kr, t.bg);
    p.rect_stroke(
        Rect::from_center_size(pos2(kx, ky), vec2(2.0 * kr, 2.0 * kr)),
        0.0,
        Stroke::new(2.0_f32, t.text),
    );
    let sun_a = 1.0 - tval;
    let moon_a = tval;
    if sun_a > 0.01 {
        pixel_circle(p, pos2(kx, ky), kr * 0.42, alpha(t.text, sun_a));
        for k in 0..8 {
            let a = k as f32 * 0.785398;
            let a1 = pos2(kx + a.cos() * kr * 0.62, ky + a.sin() * kr * 0.62);
            let a2 = pos2(kx + a.cos() * kr * 0.82, ky + a.sin() * kr * 0.82);
            p.line_segment([a1, a2], Stroke::new(1.4 * scale, alpha(t.text, sun_a)));
        }
    }
    if moon_a > 0.01 {
        pixel_circle(p, pos2(kx, ky), kr * 0.52, alpha(t.text, moon_a));
        pixel_circle(
            p,
            pos2(kx + kr * 0.30, ky - kr * 0.22),
            kr * 0.44,
            alpha(t.bg, moon_a),
        );
    }
}

fn ring(
    p: &Painter,
    cx: f32,
    cy: f32,
    r: f32,
    thick: f32,
    frac: f32,
    c_on: Color32,
    c_off: Color32,
) {
    let on = ((frac.clamp(0.0, 1.0) * 24.0) + 0.5) as i32;
    let s = (thick * 0.8).min(r * 0.17).floor().max(2.0);
    for i in 0..24 {
        let a = (135.0 + 270.0 * i as f32 / 23.0) * std::f32::consts::PI / 180.0;
        let x = (cx + a.cos() * r - s / 2.0).floor();
        let y = (cy + a.sin() * r - s / 2.0).floor();
        p.rect_filled(
            Rect::from_min_size(pos2(x, y), vec2(s, s)),
            0.0,
            if i < on { c_on } else { c_off },
        );
    }
}

fn draw_refresh_icon(p: &Painter, r: Rect, color: Color32, scale: f32) {
    let c = r.center();
    let rr = 6.5 * scale;
    let mut pts = Vec::new();
    for i in 0..=14 {
        let a = (-40.0 + 280.0 * i as f32 / 14.0).to_radians();
        pts.push(pos2(c.x + a.cos() * rr, c.y + a.sin() * rr));
    }
    p.add(Shape::line(pts, Stroke::new(1.8 * scale, color)));
    // наконечник стрелки
    let a = 240.0_f32.to_radians();
    let tip = pos2(c.x + a.cos() * rr, c.y + a.sin() * rr);
    let t1 = pos2(tip.x + 1.0 * scale, tip.y - 5.0 * scale);
    let t2 = pos2(tip.x - 5.0 * scale, tip.y - 2.5 * scale);
    p.add(Shape::convex_polygon(
        vec![tip, t1, t2],
        color,
        Stroke::NONE,
    ));
}

fn fill_under(p: &Painter, pts: &[Pos2], bottom: f32, color: Color32) {
    if pts.len() < 2 {
        return;
    }
    let mut mesh = egui::Mesh::default();
    for pt in pts {
        mesh.colored_vertex(*pt, color);
        mesh.colored_vertex(pos2(pt.x, bottom), color);
    }
    for i in 0..pts.len() - 1 {
        let a = (i * 2) as u32;
        mesh.add_triangle(a, a + 1, a + 2);
        mesh.add_triangle(a + 1, a + 3, a + 2);
    }
    p.add(Shape::mesh(mesh));
}

fn icon_button(
    ui: &mut Ui,
    p: &Painter,
    l: &Layout,
    t: &Theme,
    enabled: bool,
    active_modal: bool,
) -> (bool, bool, bool) {
    let r = l.btn_refresh;
    let resp = ui.interact(
        r,
        ui.id().with(("btn", Btn::Refresh)),
        if enabled && active_modal {
            Sense::click()
        } else {
            Sense::hover()
        },
    );
    draw_button(
        p,
        t,
        r,
        "",
        1,
        enabled,
        resp.hovered(),
        resp.is_pointer_button_down_on(),
        l.s,
    );
    draw_refresh_icon(p, r, t.text, l.s);
    (
        resp.hovered(),
        resp.is_pointer_button_down_on(),
        enabled && active_modal && resp.clicked(),
    )
}

// =====================================================================
//  ОТРИСОВКА ОСНОВНЫХ БЛОКОВ
// =====================================================================
impl App {
    fn draw_header(&mut self, ui: &mut Ui, p: &Painter, t: &Theme, l: &Layout, active: bool) {
        let s = l.s;
        let m = 22.0 * s;
        let top = (l.head.height() - 52.0 * s) / 2.0;
        let mood = self.diag.level() as usize;
        logo_mark(
            p,
            pos2(m, (l.head.height() - 48.0 * s) / 2.0),
            48.0 * s,
            t.accent,
            mood,
        );
        text(
            p,
            "SysMon",
            Rect::from_min_size(pos2(m + 54.0 * s, top), vec2(300.0 * s, 30.0 * s)),
            24.0 * s,
            true,
            t.text,
            0,
            s,
        );
        text(
            p,
            "Мониторинг · диагностика · администрирование",
            Rect::from_min_size(
                pos2(m + 55.0 * s, top + 28.0 * s),
                vec2(420.0 * s, 20.0 * s),
            ),
            12.5 * s,
            false,
            t.dim,
            0,
            s,
        );
        // чипы с краткими сведениями о компьютере (включая температуру CPU)
        let mut x = m + 54.0 * s + text_w(p, "SysMon", 24.0 * s, true, s) + 16.0 * s;
        let xmax = l.btn_ovl.left() - 16.0 * s;
        let os_short: String = {
            let o = &self.snap.metrics.os;
            if o.chars().count() > 18 {
                let mut v: String = o.chars().take(17).collect();
                v.push('…');
                v
            } else {
                o.clone()
            }
        };
        let temp_chip = match self.snap.metrics.temp_cpu {
            Some(v) => format!("Темп. {v:.0} °C"),
            None => "Темп. —".to_string(),
        };
        let _ = &os_short;
        let chips = [
            self.snap.metrics.host.clone(),
            temp_chip,
            format!(
                "{} яд. · {:.1} ГБ ОЗУ",
                self.snap.metrics.cores, self.snap.metrics.total_gb
            ),
        ];
        for (i, c) in chips.iter().enumerate() {
            if c.trim().is_empty() {
                continue;
            }
            let w = text_w(p, c, 11.5 * s, true, s) + 16.0 * s;
            if x + w > xmax {
                break;
            }
            let r = Rect::from_min_size(pos2(x, top + 4.0 * s), vec2(w, 22.0 * s));
            let hot = i == 1
                && self
                    .snap
                    .metrics
                    .temp_cpu
                    .map(|v| v >= 80.0)
                    .unwrap_or(false);
            let cc = if i == 2 { t.dim } else { t.accent };
            p.rect_filled(
                r,
                0.0,
                if hot {
                    alpha(cc, 0.14)
                } else {
                    Color32::TRANSPARENT
                },
            );
            p.rect_stroke(r, 0.0, Stroke::new(2.0_f32, cc));
            text(p, c, r, 11.5 * s, true, if hot { t.text } else { cc }, 1, s);
            x += w + 8.0 * s;
        }
        // кнопки справа
        let mut btn = |b: Btn, label: &str, style: u8, enabled: bool| -> Option<Rect> {
            let r = l.btn_rect(b);
            let resp = ui.interact(
                r,
                ui.id().with(("btn", b)),
                if enabled && active {
                    Sense::click()
                } else {
                    Sense::hover()
                },
            );
            draw_button(
                p,
                t,
                r,
                label,
                style,
                enabled,
                resp.hovered(),
                resp.is_pointer_button_down_on(),
                s,
            );
            if enabled && active && resp.clicked() {
                self.pending.push(Action::Btn(b));
            }
            Some(r)
        };
        btn(Btn::Overlay, "Оверлей", 1, true);
        let zoom_label = if self.settings.zoom > 0 {
            format!("Размер {}%", self.settings.zoom)
        } else {
            "Размер: авто".into()
        };
        btn(Btn::Zoom, &zoom_label, 1, true);
        btn(Btn::Clean, "Очистить temp", 1, true);
        btn(Btn::Report, "Отчёт HTML", 0, true);
        btn(Btn::About, "О программе", 1, true);
        let resp = ui.interact(
            l.btn_theme,
            ui.id().with(("btn", Btn::Theme)),
            if active {
                Sense::click()
            } else {
                Sense::hover()
            },
        );
        draw_theme_switch(p, t, l.btn_theme, self.theme_v, resp.hovered(), s);
        if active && resp.clicked() {
            self.pending.push(Action::Btn(Btn::Theme));
        }
        if resp.hovered() {
            ui.ctx().set_cursor_icon(CursorIcon::PointingHand);
        }
    }

    fn draw_gauge(&self, p: &Painter, t: &Theme, l: &Layout, i: usize) {
        let s = l.s;
        let r = l.gauge[i];
        if !self.modal.is_some() {
            // карточка уже нарисована в draw_background
        }
        let m = &self.snap.metrics;
        let titles = [
            "Процессор".to_string(),
            "Оперативная память".to_string(),
            "Виртуальная память".to_string(),
            format!("Диск {}", m.disk_name),
        ];
        let caps = [
            match m.temp_cpu {
                Some(v) => format!("Ядер: {} · {:.0} °C", m.cores, v),
                None => format!("Ядер: {} · тем. —", m.cores),
            },
            format!("Всего {:.1} ГБ", m.total_gb),
            "Выделено от лимита системы".to_string(),
            format!("Свободно {:.0} ГБ", m.free_disk_gb),
        ];
        let strip = !l.compact;
        let lvl = self.level_v[i];
        let c1 = t.accent;
        let rr = 36.0 * s;
        let cx = r.left() + 16.0 * s + rr + 4.0 * s;
        let cy = if strip {
            r.top() + 56.0 * s
        } else {
            r.center().y
        };
        let c_on = if lvl > 1.5 { t.bad } else { c1 };
        ring(
            p,
            cx,
            cy,
            rr - 5.0 * s,
            9.0 * s,
            self.gauge_v[i] / 100.0,
            c_on,
            alpha(t.line, 0.16),
        );
        text(
            p,
            &format!("{:.0}%", self.gauge_v[i] + 0.5),
            Rect::from_min_size(pos2(cx - rr, cy - 14.0 * s), vec2(2.0 * rr, 28.0 * s)),
            17.0 * s,
            true,
            t.text,
            1,
            s,
        );
        let tx = r.left() + 16.0 * s + 2.0 * rr + 18.0 * s;
        let tw = r.right() - tx - 10.0 * s;
        let y0 = cy - 34.0 * s;
        text(
            p,
            &titles[i],
            Rect::from_min_size(pos2(tx, y0), vec2(tw, 20.0 * s)),
            13.5 * s,
            true,
            t.text,
            0,
            s,
        );
        let st = ["Норма", "Внимание", "Критично"];
        let lvl_i = self.diag.levels[i].min(2) as usize;
        status_chip(p, t, tx, y0 + 26.0 * s, st[lvl_i], lvl, s);
        text(
            p,
            &caps[i],
            Rect::from_min_size(pos2(tx, y0 + 54.0 * s), vec2(tw, 18.0 * s)),
            12.0 * s,
            false,
            t.dim,
            0,
            s,
        );
        if strip {
            let sp = Rect::from_min_size(
                pos2(r.left() + 16.0 * s, r.top() + 106.0 * s),
                vec2(r.width() - 32.0 * s, r.height() - 106.0 * s - 14.0 * s),
            );
            if i == 3 {
                let bh = 8.0 * s;
                let by = sp.top() + 3.0 * s;
                p.rect_filled(
                    Rect::from_min_size(pos2(sp.left(), by), vec2(sp.width(), bh)),
                    bh / 2.0,
                    t.card2,
                );
                let fw = (sp.width() * (self.gauge_v[i] / 100.0).clamp(0.0, 1.0)).max(bh);
                p.rect_filled(
                    Rect::from_min_size(pos2(sp.left(), by), vec2(fw, bh)),
                    bh / 2.0,
                    c_on,
                );
                for k in 0..2 {
                    let xx = sp.left() + sp.width() * (monitor::TH[3][k] as f32 / 100.0);
                    p.line_segment(
                        [pos2(xx, by - 2.0 * s), pos2(xx, by + bh + 2.0 * s)],
                        Stroke::new(1.0_f32, alpha(t.dim, 0.7)),
                    );
                }
                text(
                    p,
                    &format!(
                        "Занято {:.0} из {:.0} ГБ",
                        (m.disk_total_gb - m.free_disk_gb).max(0.0),
                        m.disk_total_gb
                    ),
                    Rect::from_min_size(
                        pos2(sp.left(), by + bh + 3.0 * s),
                        vec2(sp.width(), 16.0 * s),
                    ),
                    11.5 * s,
                    false,
                    t.dim,
                    0,
                    s,
                );
            } else {
                self.draw_sparkline(p, &self.hist_all[i], sp, c_on);
            }
        }
    }

    fn draw_sparkline(&self, p: &Painter, hv: &[f64], pr: Rect, color: Color32) {
        let n = hv.len();
        if n < 2 || pr.width() <= 0.0 {
            return;
        }
        let step_x = pr.width() / (HISTORY_MAX - 1) as f32;
        let mut pts: Vec<Pos2> = Vec::with_capacity(n);
        for (i, v) in hv.iter().enumerate() {
            let x = pr.right() - (n - 1 - i) as f32 * step_x;
            let y = pr.bottom() - ((*v as f32 / 100.0).clamp(0.0, 1.0)) * pr.height();
            pts.push(pos2(x, y));
        }
        fill_under(p, &pts, pr.bottom(), alpha(color, 0.14));
        p.add(Shape::line(pts, Stroke::new(1.8_f32, color)));
    }

    fn draw_score(&self, p: &Painter, t: &Theme, l: &Layout) {
        let s = l.s;
        let r = l.score;
        text(
            p,
            "Состояние системы",
            Rect::from_min_size(
                pos2(r.left() + 18.0 * s, r.top() + 12.0 * s),
                vec2(r.width() - 36.0 * s, 20.0 * s),
            ),
            13.5 * s,
            true,
            t.dim,
            0,
            s,
        );
        let rr = (64.0 * s).min((r.height() - 52.0 * s) / 2.0);
        let cx = r.left() + 20.0 * s + rr;
        let cy = r.top() + 38.0 * s + (r.height() - 38.0 * s) / 2.0;
        let c_on = if self.score_lvl_v > 1.5 {
            t.bad
        } else {
            t.accent
        };
        ring(
            p,
            cx,
            cy,
            rr - 7.0 * s,
            13.0 * s,
            self.score_v / 100.0,
            c_on,
            alpha(t.line, 0.16),
        );
        text(
            p,
            &format!("{:.0}", self.score_v + 0.5),
            Rect::from_min_size(pos2(cx - rr, cy - 26.0 * s), vec2(2.0 * rr, 40.0 * s)),
            36.0 * s,
            true,
            t.text,
            1,
            s,
        );
        text(
            p,
            "из 100",
            Rect::from_min_size(pos2(cx - rr, cy + 12.0 * s), vec2(2.0 * rr, 18.0 * s)),
            11.5 * s,
            false,
            t.dim,
            1,
            s,
        );
        let tx = cx + rr + 20.0 * s;
        let col_w = 150.0 * s;
        let bx = tx + col_w + 16.0 * s;
        let bw = r.right() - bx - 18.0 * s;
        let bars = bw > 150.0 * s;
        let tw = if bars {
            col_w
        } else {
            r.right() - tx - 14.0 * s
        };
        let status = self.diag.status();
        let sc = if self.score_v < 60.0 { t.bad } else { t.text };
        text(
            p,
            status,
            Rect::from_min_size(pos2(tx, cy - 44.0 * s), vec2(tw, 52.0 * s)),
            if bars { 17.0 * s } else { 21.0 * s },
            true,
            sc,
            0,
            s,
        );
        let issues = self.diag.advices.iter().filter(|a| a.level > 0).count();
        let issue_txt = if issues > 0 {
            format!("Замечаний: {issues}")
        } else {
            "Замечаний нет".into()
        };
        text(
            p,
            &issue_txt,
            Rect::from_min_size(pos2(tx, cy + 12.0 * s), vec2(tw, 20.0 * s)),
            13.0 * s,
            false,
            t.text,
            0,
            s,
        );
        let up = fmt_uptime(self.snap.metrics.uptime_h * 3600.0);
        text(
            p,
            &format!("Работает: {up}"),
            Rect::from_min_size(pos2(tx, cy + 34.0 * s), vec2(tw, 20.0 * s)),
            12.0 * s,
            false,
            t.dim,
            0,
            s,
        );
        if bars {
            let nm = ["Процессор", "ОЗУ", "Виртуальная", "Диск"];
            let rh = 27.0 * s;
            let mut y = cy - 2.0 * rh + 2.0 * s;
            let lw = 72.0 * s;
            let vw = 40.0 * s;
            let trk = bw - lw - vw - 8.0 * s;
            for i in 0..4 {
                let v = (self.gauge_v[i] / 100.0).clamp(0.0, 1.0);
                let by = y + rh / 2.0 - 4.0 * s;
                text(
                    p,
                    nm[i],
                    Rect::from_min_size(pos2(bx, y), vec2(lw, rh)),
                    12.0 * s,
                    false,
                    t.dim,
                    0,
                    s,
                );
                let x0 = bx + lw;
                p.rect_filled(
                    Rect::from_min_size(pos2(x0, by), vec2(trk, 8.0 * s)),
                    4.0 * s,
                    t.card2,
                );
                let c_fill = if self.level_v[i] > 1.5 {
                    t.bad
                } else {
                    t.accent
                };
                p.rect_filled(
                    Rect::from_min_size(pos2(x0, by), vec2((trk * v).max(8.0 * s), 8.0 * s)),
                    4.0 * s,
                    c_fill,
                );
                for k in 0..2 {
                    let xx = x0 + trk * (monitor::TH[i][k] as f32 / 100.0);
                    p.line_segment(
                        [pos2(xx, by - 2.0 * s), pos2(xx, by + 10.0 * s)],
                        Stroke::new(1.0_f32, alpha(t.dim, 0.7)),
                    );
                }
                text(
                    p,
                    &format!("{:.0}%", self.gauge_v[i] + 0.5),
                    Rect::from_min_size(pos2(x0 + trk + 6.0 * s, y), vec2(vw, rh)),
                    12.0 * s,
                    true,
                    t.text,
                    2,
                    s,
                );
                y += rh;
            }
        }
    }

    fn smooth_points(hv: &[f64], pr: Rect, shift: f32, s: f32) -> Vec<Pos2> {
        let n = hv.len();
        if n < 2 {
            return Vec::new();
        }
        let step_x = pr.width() / (HISTORY_MAX - 1) as f32;
        let raw: Vec<Pos2> = hv
            .iter()
            .enumerate()
            .map(|(i, v)| {
                let x = pr.right() - (n - 1 - i) as f32 * step_x + shift * step_x;
                let y = (pr.bottom() - ((*v as f32 / 100.0).clamp(0.0, 1.0)) * pr.height())
                    .clamp(pr.top(), pr.bottom());
                pos2(x, y)
            })
            .collect();
        // Catmull-Rom: мягкая кривая без резких изломов, график обновляется плавно
        let mut out = Vec::with_capacity((n - 1) * 6 + 1);
        let sub = 5;
        for i in 0..n - 1 {
            let p0 = raw[i.saturating_sub(1)];
            let p1 = raw[i];
            let p2 = raw[i + 1];
            let p3 = raw[(i + 2).min(n - 1)];
            for k in 0..sub {
                let tt = k as f32 / sub as f32;
                let t2 = tt * tt;
                let t3 = t2 * tt;
                let x = 0.5
                    * ((2.0 * p1.x)
                        + (-p0.x + p2.x) * tt
                        + (2.0 * p0.x - 5.0 * p1.x + 4.0 * p2.x - p3.x) * t2
                        + (-p0.x + 3.0 * p1.x - 3.0 * p2.x + p3.x) * t3);
                let y = 0.5
                    * ((2.0 * p1.y)
                        + (-p0.y + p2.y) * tt
                        + (2.0 * p0.y - 5.0 * p1.y + 4.0 * p2.y - p3.y) * t2
                        + (-p0.y + 3.0 * p1.y - 3.0 * p2.y + p3.y) * t3);
                out.push(pos2(x, y.clamp(pr.top(), pr.bottom())));
            }
        }
        let last = raw[n - 1];
        out.push(last);
        let _ = s;
        out
    }

    fn draw_chart(&self, p: &Painter, t: &Theme, l: &Layout) {
        let s = l.s;
        let r = l.chart;
        text(
            p,
            "Нагрузка за последние 90 секунд",
            Rect::from_min_size(
                pos2(r.left() + 18.0 * s, r.top() + 12.0 * s),
                vec2(320.0 * s, 20.0 * s),
            ),
            13.5 * s,
            true,
            t.dim,
            0,
            s,
        );
        let w2 = text_w(p, "Память", 12.0 * s, false, s);
        let w1 = text_w(p, "Процессор", 12.0 * s, false, s);
        let mut lx = r.right() - 18.0 * s;
        lx -= w2;
        text(
            p,
            "Память",
            Rect::from_min_size(pos2(lx, r.top() + 12.0 * s), vec2(w2 + 4.0 * s, 20.0 * s)),
            12.0 * s,
            false,
            t.dim,
            0,
            s,
        );
        pixel_circle(
            p,
            pos2(lx - 9.0 * s, r.top() + 22.0 * s),
            4.0 * s,
            t.accent2,
        );
        lx -= 9.0 * s + 4.0 * s + 16.0 * s + w1;
        text(
            p,
            "Процессор",
            Rect::from_min_size(pos2(lx, r.top() + 12.0 * s), vec2(w1 + 4.0 * s, 20.0 * s)),
            12.0 * s,
            false,
            t.dim,
            0,
            s,
        );
        pixel_circle(p, pos2(lx - 9.0 * s, r.top() + 22.0 * s), 4.0 * s, t.accent);
        let pr = Rect::from_min_size(
            pos2(r.left() + 44.0 * s, r.top() + 46.0 * s),
            vec2(
                r.width() - 44.0 * s - 18.0 * s,
                r.height() - 46.0 * s - 18.0 * s,
            ),
        );
        for k in 0..=2 {
            let yy = pr.top() + pr.height() * k as f32 / 2.0;
            p.line_segment(
                [pos2(pr.left(), yy), pos2(pr.right(), yy)],
                Stroke::new(1.0_f32, t.card2),
            );
            let lab = ["100", "50", "0"][k];
            text(
                p,
                lab,
                Rect::from_min_size(
                    pos2(r.left() + 10.0 * s, yy - 8.0 * s),
                    vec2(28.0 * s, 16.0 * s),
                ),
                10.5 * s,
                false,
                t.dim,
                2,
                s,
            );
        }
        // обрезка по области графика
        let clip = p.with_clip_rect(pr.expand(4.0 * s));
        let ram_pts = Self::smooth_points(&self.hist_all[1], pr, self.chart_shift, s);
        let cpu_pts = Self::smooth_points(&self.hist_all[0], pr, self.chart_shift, s);
        if cpu_pts.len() >= 2 {
            fill_under(&clip, &cpu_pts, pr.bottom(), alpha(t.accent, 0.10));
            clip.add(Shape::line(cpu_pts, Stroke::new(2.2 * s, t.accent)));
        }
        if ram_pts.len() >= 2 {
            clip.add(Shape::line(
                ram_pts,
                Stroke::new(1.8 * s, alpha(t.accent2, 0.55)),
            ));
        }
    }

    fn draw_processes(&mut self, ui: &mut Ui, p: &Painter, t: &Theme, l: &Layout, active: bool) {
        let s = l.s;
        let r = l.procs;
        text(
            p,
            "Процессы",
            Rect::from_min_size(
                pos2(r.left() + 18.0 * s, r.top() + 10.0 * s),
                vec2(140.0 * s, 32.0 * s),
            ),
            15.0 * s,
            true,
            t.text,
            0,
            s,
        );
        let cw = text_w(p, "Процессы", 15.0 * s, true, s);
        let cnt = format!("{}", self.snap.procs.len());
        let chip_r = Rect::from_min_size(
            pos2(r.left() + 18.0 * s + cw + 10.0 * s, r.top() + 15.0 * s),
            vec2(text_w(p, &cnt, 11.5 * s, true, s) + 18.0 * s, 22.0 * s),
        );
        p.rect_stroke(chip_r, 0.0, Stroke::new(2.0_f32, t.accent));
        text(p, &cnt, chip_r, 11.5 * s, true, t.accent, 1, s);
        let (_, _, rclick) = icon_button(ui, p, l, t, true, active);
        if rclick {
            self.pending.push(Action::Btn(Btn::Refresh));
        }
        let sel_ok = self
            .sel_pid
            .map(|pid| self.snap.procs.iter().any(|q| q.pid == pid))
            .unwrap_or(false);
        let resp = ui.interact(
            l.btn_kill,
            ui.id().with(("btn", Btn::Kill)),
            if active && sel_ok {
                Sense::click()
            } else {
                Sense::hover()
            },
        );
        draw_button(
            p,
            t,
            l.btn_kill,
            "Завершить",
            2,
            sel_ok,
            resp.hovered(),
            resp.is_pointer_button_down_on(),
            s,
        );
        if active && sel_ok && resp.clicked() {
            self.pending.push(Action::Btn(Btn::Kill));
        }
        let col_pid = l.phead.left() + l.phead.width() * 0.60;
        let col_thr = l.phead.left() + l.phead.width() * 0.76;
        let col_mem = l.phead.right();
        text(
            p,
            "ИМЯ",
            Rect::from_min_size(
                pos2(l.phead.left() + 12.0 * s, l.phead.top()),
                vec2(100.0 * s, l.phead.height()),
            ),
            10.5 * s,
            true,
            t.dim,
            0,
            s,
        );
        text(
            p,
            "PID",
            Rect::from_min_size(
                pos2(col_pid - 80.0 * s, l.phead.top()),
                vec2(80.0 * s, l.phead.height()),
            ),
            10.5 * s,
            true,
            t.dim,
            2,
            s,
        );
        text(
            p,
            "ЦП",
            Rect::from_min_size(
                pos2(col_thr - 80.0 * s, l.phead.top()),
                vec2(80.0 * s, l.phead.height()),
            ),
            10.5 * s,
            true,
            t.dim,
            2,
            s,
        );
        text(
            p,
            "ПАМЯТЬ",
            Rect::from_min_size(
                pos2(col_mem - 100.0 * s - 8.0 * s, l.phead.top()),
                vec2(100.0 * s, l.phead.height()),
            ),
            10.5 * s,
            true,
            t.dim,
            2,
            s,
        );
        p.line_segment(
            [
                pos2(l.phead.left(), l.phead.bottom()),
                pos2(l.phead.right(), l.phead.bottom()),
            ],
            Stroke::new(1.0_f32, t.line),
        );
        // прокрутка и клики
        let pointer = ui.input(|i| i.pointer.interact_pos());
        let scroll_delta = ui.input(|i| i.smooth_scroll_delta.y);
        let row_h = l.row_h;
        let max_scroll = ((self.snap.procs.len() as f32) * row_h - l.plist.height()).max(0.0);
        if active {
            if let Some(pos) = pointer {
                if l.plist.contains(pos) && scroll_delta.abs() > 0.01 {
                    self.scroll_t = (self.scroll_t - scroll_delta).clamp(0.0, max_scroll);
                }
                let idx = ((pos.y - l.plist.top() + self.scroll_v) / row_h).floor() as i32;
                self.hover_row = if l.plist.contains(pos)
                    && idx >= 0
                    && (idx as usize) < self.snap.procs.len()
                {
                    Some(idx as usize)
                } else {
                    None
                };
            }
            let list_resp = ui.interact(l.plist, ui.id().with("proc_list"), Sense::click());
            if list_resp.clicked() {
                if let Some(pos) = ui.input(|i| i.pointer.interact_pos()) {
                    if l.plist.contains(pos) {
                        let idx = ((pos.y - l.plist.top() + self.scroll_v) / row_h).floor() as i32;
                        if idx >= 0 && (idx as usize) < self.snap.procs.len() {
                            self.pending.push(Action::Row(idx as usize));
                        }
                    }
                }
            }
        } else {
            self.hover_row = None;
        }
        // список
        let clip = p.with_clip_rect(l.plist);
        let n = self.snap.procs.len();
        let first = (self.scroll_v / row_h).floor().max(0.0) as usize;
        let mut max_mem = 1u64;
        for q in &self.snap.procs {
            if q.mem > max_mem {
                max_mem = q.mem;
            }
        }
        for i in first..n {
            let y = l.plist.top() + i as f32 * row_h - self.scroll_v;
            if y > l.plist.bottom() {
                break;
            }
            let q: &ProcInfo = &self.snap.procs[i];
            let rx = l.plist.left() + 10.0 * s;
            let rw = l.plist.width() - 20.0 * s - 6.0 * s;
            let row_r = Rect::from_min_size(pos2(rx, y + 1.0 * s), vec2(rw, row_h - 2.0 * s));
            if self.sel_pid == Some(q.pid) {
                p.rect_filled(row_r, 9.0 * s, alpha(t.accent, 0.20));
            } else if self.hover_row == Some(i) {
                p.rect_filled(row_r, 9.0 * s, t.card2);
            }
            let name_w = col_pid - 90.0 * s - (l.phead.left() + 12.0 * s);
            text(
                &clip,
                &q.name,
                Rect::from_min_size(pos2(l.phead.left() + 12.0 * s, y), vec2(name_w, row_h)),
                13.0 * s,
                false,
                t.text,
                0,
                s,
            );
            let frac = (q.mem as f64 / max_mem as f64) as f32;
            p.rect_filled(
                Rect::from_min_size(
                    pos2(l.phead.left() + 12.0 * s, y + row_h - 7.0 * s),
                    vec2((name_w * frac).max(2.0 * s), 3.0 * s),
                ),
                1.5 * s,
                alpha(t.accent, 0.55),
            );
            text(
                p,
                &format!("{}", q.pid),
                Rect::from_min_size(pos2(col_pid - 80.0 * s, y), vec2(80.0 * s, row_h)),
                12.5 * s,
                false,
                t.dim,
                2,
                s,
            );
            let cpu_txt = if q.cpu >= 0.05 {
                format!("{:.1}%", q.cpu)
            } else {
                "0".into()
            };
            text(
                p,
                &cpu_txt,
                Rect::from_min_size(pos2(col_thr - 80.0 * s, y), vec2(80.0 * s, row_h)),
                12.5 * s,
                false,
                if q.cpu >= 10.0 { t.dim } else { t.dim },
                2,
                s,
            );
            let mb = q.mem as f64 / 1_048_576.0;
            let mem_txt = if mb >= 1024.0 {
                format!("{:.1} ГБ", mb / 1024.0)
            } else {
                format!("{:.1} МБ", mb)
            };
            text(
                p,
                &mem_txt,
                Rect::from_min_size(
                    pos2(col_mem - 110.0 * s - 8.0 * s, y),
                    vec2(110.0 * s, row_h),
                ),
                12.5 * s,
                true,
                t.text,
                2,
                s,
            );
        }
        let total = n as f32 * row_h;
        if total > l.plist.height() {
            let th = (l.plist.height() * l.plist.height() / total).max(24.0 * s);
            let ty = l.plist.top()
                + (l.plist.height() - th) * (self.scroll_v / (total - l.plist.height()).max(1.0));
            p.rect_filled(
                Rect::from_min_size(pos2(l.plist.right() - 8.0 * s, ty), vec2(4.0 * s, th)),
                2.0 * s,
                alpha(t.dim, 0.5),
            );
        }
    }

    fn draw_advice(&mut self, ui: &mut Ui, p: &Painter, t: &Theme, l: &Layout, active: bool) {
        let s = l.s;
        let r = l.adv;
        // вкладки
        let names = ["Советы", "Нагрузка", "Автозагрузка"];
        let tv = self.tab_v.clamp(0.0, 2.0);
        let i0 = (tv as usize).min(1);
        let f = tv - i0 as f32;
        let px = l.tabs[i0].left() + (l.tabs[i0 + 1].left() - l.tabs[i0].left()) * f;
        let pw = l.tabs[i0].width() + (l.tabs[i0 + 1].width() - l.tabs[i0].width()) * f;
        p.rect_filled(
            Rect::from_min_size(pos2(px, l.tabs[0].top()), vec2(pw, l.tabs[0].height())),
            l.tabs[0].height() / 2.0,
            alpha(t.accent, 0.16),
        );
        for i in 0..3 {
            let resp = ui.interact(
                l.tabs[i],
                ui.id().with(("btn", Btn::Tab(i))),
                if active {
                    Sense::click()
                } else {
                    Sense::hover()
                },
            );
            if active && resp.clicked() {
                self.pending.push(Action::Btn(Btn::Tab(i)));
            }
            if resp.hovered() {
                ui.ctx().set_cursor_icon(CursorIcon::PointingHand);
            }
            let prox = (1.0 - (tv - i as f32).abs()).clamp(0.0, 1.0);
            text(
                p,
                names[i],
                l.tabs[i],
                12.5 * s,
                true,
                mix(t.dim, t.accent, prox),
                1,
                s,
            );
        }
        let x = r.left() + 18.0 * s;
        let w = r.width() - 36.0 * s;
        let y = r.top() + 54.0 * s;
        let bottom = r.bottom() - 10.0 * s;
        let clip = p.with_clip_rect(Rect::from_min_size(
            pos2(r.left(), r.top() + 46.0 * s),
            vec2(r.width(), r.height() - 52.0 * s),
        ));
        match self.adv_tab {
            0 => self.draw_advice_tab(&clip, t, s, x, y, w, bottom),
            1 => self.draw_load_tab(&clip, t, s, x, y, w, bottom),
            _ => self.draw_auto_tab(ui, &clip, t, l, active, x, y, w, bottom),
        }
    }

    fn draw_advice_tab(
        &self,
        p: &Painter,
        t: &Theme,
        s: f32,
        x: f32,
        y0: f32,
        w: f32,
        bottom: f32,
    ) {
        let mut y = y0;
        if self.diag.advices.is_empty() {
            let cy = y + 20.0 * s;
            p.rect_filled(
                Rect::from_center_size(pos2(x + 20.0 * s, cy), vec2(34.0 * s, 34.0 * s)),
                0.0,
                alpha(t.card2, 0.9),
            );
            // галочка
            let ck = [
                pos2(x + 11.0 * s, cy),
                pos2(x + 18.0 * s, cy + 7.0 * s),
                pos2(x + 30.0 * s, cy - 8.0 * s),
            ];
            p.add(Shape::line(ck.to_vec(), Stroke::new(3.0 * s, t.text)));
            text(
                p,
                "Всё в порядке",
                Rect::from_min_size(
                    pos2(x + 52.0 * s, y + 1.0 * s),
                    vec2(w - 52.0 * s, 20.0 * s),
                ),
                14.5 * s,
                true,
                t.text,
                0,
                s,
            );
            text(
                p,
                "Проблем не обнаружено",
                Rect::from_min_size(
                    pos2(x + 52.0 * s, y + 21.0 * s),
                    vec2(w - 52.0 * s, 18.0 * s),
                ),
                12.0 * s,
                false,
                t.dim,
                0,
                s,
            );
            y += 52.0 * s;
        } else {
            let mut shown = 0;
            for (i, a) in self.diag.advices.iter().enumerate() {
                let th = wrap_h(p, &a.text, w - 14.0 * s, 12.0 * s, false, s);
                let ih = 20.0 * s + th + 14.0 * s;
                if y + ih > bottom && shown > 0 {
                    text(
                        p,
                        &format!("…и ещё замечаний: {}", self.diag.advices.len() - i),
                        Rect::from_min_size(pos2(x, y), vec2(w, 18.0 * s)),
                        11.5 * s,
                        false,
                        t.dim,
                        0,
                        s,
                    );
                    break;
                }
                let c = if a.level == 2 { t.bad } else { t.accent };
                p.rect_filled(
                    Rect::from_min_size(pos2(x, y + 2.0 * s), vec2(4.0 * s, ih - 8.0 * s)),
                    2.0 * s,
                    alpha(c, 0.9),
                );
                text(
                    p,
                    &a.title,
                    Rect::from_min_size(pos2(x + 14.0 * s, y), vec2(w - 14.0 * s, 20.0 * s)),
                    13.0 * s,
                    true,
                    c,
                    0,
                    s,
                );
                text_wrap(
                    p,
                    &a.text,
                    pos2(x + 14.0 * s, y + 20.0 * s),
                    w - 14.0 * s,
                    12.0 * s,
                    false,
                    t.dim,
                    s,
                );
                y += ih;
                shown += 1;
            }
        }
        if bottom - y >= 30.0 * s + 3.0 * 22.0 * s {
            y += 4.0 * s;
            p.line_segment([pos2(x, y), pos2(x + w, y)], Stroke::new(1.0_f32, t.line));
            y += 10.0 * s;
            text(
                p,
                "СИСТЕМА",
                Rect::from_min_size(pos2(x, y), vec2(w, 18.0 * s)),
                10.5 * s,
                true,
                t.dim,
                0,
                s,
            );
            y += 22.0 * s;
            let m = &self.snap.metrics;
            let up = fmt_uptime(m.uptime_h * 3600.0);
            let temp = m
                .temp_cpu
                .map(|v| format!("{v:.0} °C"))
                .unwrap_or_else(|| "нет данных".into());
            let rows: [(String, String); 8] = [
                ("Компьютер".into(), m.host.clone()),
                ("Система".into(), m.os.clone()),
                ("Процессор".into(), m.cpu_model.clone()),
                ("Ядра".into(), format!("{}", m.cores)),
                ("Память".into(), format!("{:.1} ГБ", m.total_gb)),
                (
                    "Диск".into(),
                    format!(
                        "{:.0} из {:.0} ГБ свободно",
                        m.free_disk_gb, m.disk_total_gb
                    ),
                ),
                ("Температура".into(), temp),
                ("Работает".into(), up),
            ];
            for (k, v) in rows.iter() {
                if v.is_empty() {
                    continue;
                }
                if y + 22.0 * s > bottom {
                    break;
                }
                text(
                    p,
                    k,
                    Rect::from_min_size(pos2(x, y), vec2(96.0 * s, 22.0 * s)),
                    12.0 * s,
                    false,
                    t.dim,
                    0,
                    s,
                );
                text(
                    p,
                    v,
                    Rect::from_min_size(pos2(x + 100.0 * s, y), vec2(w - 100.0 * s, 22.0 * s)),
                    12.0 * s,
                    true,
                    t.text,
                    0,
                    s,
                );
                y += 22.0 * s;
            }
        }
        if bottom - y >= 120.0 * s {
            let side = ((bottom - y - 44.0 * s).min(144.0 * s)).min(w);
            let side = (side / 24.0).floor() * 24.0;
            let my = y + (bottom - y - side - 26.0 * s) / 2.0;
            let mood = self.diag.level() as usize;
            logo_mark(p, pos2(x + (w - side) / 2.0, my), side, t.text, mood);
            let say = [
                "Пиксель: всё в порядке",
                "Пиксель: есть замечания",
                "Пиксель: нужна помощь",
            ];
            text(
                p,
                say[mood.min(2)],
                Rect::from_min_size(pos2(x, my + side + 6.0 * s), vec2(w, 20.0 * s)),
                13.0 * s,
                false,
                t.dim,
                1,
                s,
            );
        }
    }

    fn draw_load_tab(&self, p: &Painter, t: &Theme, s: f32, x: f32, y0: f32, w: f32, bottom: f32) {
        let m = &self.snap.metrics;
        let mut y = y0;
        let row = |p: &Painter, y: f32, label: &str, val: &str| {
            text(
                p,
                label,
                Rect::from_min_size(pos2(x, y), vec2(54.0 * s, 22.0 * s)),
                12.0 * s,
                false,
                t.dim,
                0,
                s,
            );
            text(
                p,
                val,
                Rect::from_min_size(pos2(x + 58.0 * s, y), vec2(w - 58.0 * s, 22.0 * s)),
                12.0 * s,
                true,
                t.text,
                0,
                s,
            );
        };
        let net = format!(
            "приём {} · отдача {}",
            monitor::rate_text(m.net_down),
            monitor::rate_text(m.net_up)
        );
        row(p, y, "Сеть", &net);
        y += 22.0 * s;
        let pw = match m.battery {
            Some(b) => format!(
                "батарея {b}%{}",
                if m.on_ac {
                    " · подключено питание"
                } else {
                    ""
                }
            ),
            None => "от сети".into(),
        };
        row(p, y, "Питание", &pw);
        y += 26.0 * s;
        row(
            p,
            y,
            "Средняя",
            &format!(
                "нагрузка {:.2} · {:.2} · {:.2}",
                m.load_avg.0, m.load_avg.1, m.load_avg.2
            ),
        );
        y += 28.0 * s;
        if bottom - y >= 44.0 * s {
            p.line_segment([pos2(x, y), pos2(x + w, y)], Stroke::new(1.0_f32, t.line));
            y += 8.0 * s;
            text(
                p,
                "ТОП ПО ПРОЦЕССОРУ",
                Rect::from_min_size(pos2(x, y), vec2(w, 18.0 * s)),
                10.5 * s,
                true,
                t.dim,
                0,
                s,
            );
            y += 22.0 * s;
            if self.snap.top_cpu.is_empty() {
                text(
                    p,
                    "Пока ничего заметного — компьютер отдыхает",
                    Rect::from_min_size(pos2(x, y), vec2(w, 20.0 * s)),
                    12.0 * s,
                    false,
                    t.dim,
                    0,
                    s,
                );
                y += 24.0 * s;
            }
            for q in self.snap.top_cpu.iter() {
                if y + 22.0 * s > bottom {
                    break;
                }
                let bar_w = 64.0 * s;
                let pct_w = 46.0 * s;
                text(
                    p,
                    &q.name,
                    Rect::from_min_size(pos2(x, y), vec2(w - bar_w - pct_w - 12.0 * s, 22.0 * s)),
                    12.0 * s,
                    false,
                    t.text,
                    0,
                    s,
                );
                let bx = x + w - bar_w - pct_w - 6.0 * s;
                p.rect_filled(
                    Rect::from_min_size(pos2(bx, y + 8.0 * s), vec2(bar_w, 6.0 * s)),
                    3.0 * s,
                    t.card2,
                );
                let fw = (bar_w * (q.cpu / 100.0 * 2.0).min(1.0)).max(6.0 * s);
                p.rect_filled(
                    Rect::from_min_size(pos2(bx, y + 8.0 * s), vec2(fw, 6.0 * s)),
                    3.0 * s,
                    t.accent,
                );
                text(
                    p,
                    &format!("{:.1}%", q.cpu),
                    Rect::from_min_size(pos2(x + w - pct_w, y), vec2(pct_w, 22.0 * s)),
                    12.0 * s,
                    true,
                    t.text,
                    2,
                    s,
                );
                y += 22.0 * s;
            }
        }
        if m.cores > 0 && bottom - y >= 70.0 * s {
            y += 4.0 * s;
            p.line_segment([pos2(x, y), pos2(x + w, y)], Stroke::new(1.0_f32, t.line));
            y += 8.0 * s;
            text(
                p,
                &format!("ЯДРА ПРОЦЕССОРА · {}", m.cores),
                Rect::from_min_size(pos2(x, y), vec2(w, 18.0 * s)),
                10.5 * s,
                true,
                t.dim,
                0,
                s,
            );
            y += 24.0 * s;
            let n = m.cores.min(32);
            let gap = 3.0 * s;
            let bw = (22.0 * s).min((w - (n as f32 - 1.0) * gap) / n as f32);
            let bh = (40.0 * s).min(bottom - y - 2.0 * s);
            if bh > 12.0 * s {
                for i in 0..n {
                    let bx = x + i as f32 * (bw + gap);
                    let v =
                        (m.core_load.get(i).copied().unwrap_or(0.0) / 100.0).clamp(0.0, 1.0) as f32;
                    p.rect_filled(
                        Rect::from_min_size(pos2(bx, y), vec2(bw, bh)),
                        3.0 * s,
                        t.card2,
                    );
                    let fh = (bh * v).max(2.0 * s);
                    p.rect_filled(
                        Rect::from_min_size(pos2(bx, y + bh - fh), vec2(bw, fh)),
                        3.0 * s,
                        t.accent,
                    );
                }
            }
        }
    }

    fn draw_auto_tab(
        &mut self,
        ui: &mut Ui,
        p: &Painter,
        t: &Theme,
        l: &Layout,
        active: bool,
        x: f32,
        y0: f32,
        w: f32,
        bottom: f32,
    ) {
        let s = l.s;
        let mut y = y0;
        text_wrap(
            p,
            "Запускаются вместе с рабочим столом. Переключатель отключает запуск, не удаляя файл.",
            pos2(x, y),
            w,
            11.5 * s,
            false,
            t.dim,
            s,
        );
        y += 40.0 * s;
        if self.snap.autostart.is_empty() {
            text(
                p,
                "Записей автозагрузки не найдено",
                Rect::from_min_size(pos2(x, y), vec2(w, 22.0 * s)),
                12.5 * s,
                false,
                t.text,
                0,
                s,
            );
            return;
        }
        for (i, item) in self.snap.autostart.clone().iter().enumerate() {
            if y + 34.0 * s > bottom {
                text(
                    p,
                    &format!("…и ещё записей: {}", self.snap.autostart.len() - i),
                    Rect::from_min_size(pos2(x, y), vec2(w, 20.0 * s)),
                    11.5 * s,
                    false,
                    t.dim,
                    0,
                    s,
                );
                break;
            }
            text(
                p,
                &item.name,
                Rect::from_min_size(pos2(x, y), vec2(w - 64.0 * s, 18.0 * s)),
                12.5 * s,
                true,
                t.text,
                0,
                s,
            );
            text(
                p,
                &item.cmd,
                Rect::from_min_size(pos2(x, y + 17.0 * s), vec2(w - 64.0 * s, 16.0 * s)),
                10.5 * s,
                false,
                t.dim,
                0,
                s,
            );
            let sw = Rect::from_min_size(
                pos2(x + w - 46.0 * s, y + 4.0 * s),
                vec2(44.0 * s, 24.0 * s),
            );
            let resp = ui.interact(
                sw,
                ui.id().with(("auto", i)),
                if active {
                    Sense::click()
                } else {
                    Sense::hover()
                },
            );
            if active && resp.clicked() {
                self.pending.push(Action::AutoToggle(i));
            }
            if resp.hovered() {
                ui.ctx().set_cursor_icon(CursorIcon::PointingHand);
            }
            mini_switch(p, t, sw, if item.enabled { 1.0 } else { 0.0 }, s);
            y += 36.0 * s;
        }
    }

    fn draw_footer(&self, p: &Painter, t: &Theme, l: &Layout) {
        let s = l.s;
        let m = 22.0 * s;
        text(
            p,
            &format!("SysMon {APP_VER} · мониторинг и диагностика · Rust-порт"),
            Rect::from_min_size(pos2(m, l.foot.top()), vec2(l.w * 0.5, l.foot.height())),
            11.5 * s,
            false,
            t.dim,
            0,
            s,
        );
        text(
            p,
            "Ctrl +/− — размер · T — тема · F5 — обновить · Del — завершить",
            Rect::from_min_size(
                pos2(l.w * 0.5, l.foot.top()),
                vec2(l.w * 0.5 - m, l.foot.height()),
            ),
            11.5 * s,
            false,
            t.dim,
            2,
            s,
        );
    }

    fn draw_overlay_hud(&self, p: &Painter, _t: &Theme, rect: Rect, scale: f32, alpha_mul: f32) {
        let o = &self.settings.overlay;
        let m = &self.snap.metrics;
        let values = self.overlay_values(m);
        let title_h = if o.compact { 0.0 } else { 20.0 * scale };
        let row_h = if o.compact {
            17.0 * scale
        } else {
            20.0 * scale
        };
        let shown: Vec<usize> = (0..12).filter(|i| o.show[*i]).collect();
        let cols = if o.compact { 2 } else { 1 };
        let rows = ((shown.len() + cols - 1) / cols).max(1);
        let w = rect.width();
        let graph_h = if o.graphs && !o.compact {
            46.0 * scale
        } else {
            0.0
        };
        let h = title_h + rows as f32 * row_h + graph_h + 16.0 * scale;
        let r = Rect::from_min_size(rect.min, vec2(w, h));
        let bg = if self.theme_v > 0.5 {
            Color32::from_rgb(10, 10, 10)
        } else {
            Color32::from_rgb(255, 255, 255)
        };
        let fg = if self.theme_v > 0.5 {
            Color32::WHITE
        } else {
            Color32::from_rgb(10, 10, 10)
        };
        let a = (o.opacity as f32 / 100.0) * alpha_mul;
        p.rect_filled(r, 0.0, alpha(bg, a));
        p.rect_stroke(r, 0.0, Stroke::new(2.0_f32, alpha(fg, a)));
        if !o.compact {
            text(
                p,
                "SYSMON OVERLAY",
                Rect::from_min_size(
                    r.min + vec2(8.0 * scale, 4.0 * scale),
                    vec2(w - 16.0 * scale, 16.0 * scale),
                ),
                10.0 * scale,
                true,
                alpha(fg, a),
                0,
                scale,
            );
        }
        let y = r.top() + 8.0 * scale + title_h;
        let col_w = (w - 16.0 * scale) / cols as f32;
        for (k, idx) in shown.iter().enumerate() {
            let col = k % cols;
            let row = k / cols;
            let cx = r.left() + 8.0 * scale + col as f32 * col_w;
            let cy = y + row as f32 * row_h;
            let name = if o.labels { OVERLAY_NAMES[*idx] } else { "" };
            let val = format!("{}{}", values[*idx], OVERLAY_UNITS[*idx]);
            if o.labels {
                text(
                    p,
                    name,
                    Rect::from_min_size(pos2(cx, cy), vec2(col_w * 0.58, row_h)),
                    10.5 * scale,
                    false,
                    alpha(fg, a * 0.8),
                    0,
                    scale,
                );
                text(
                    p,
                    &val,
                    Rect::from_min_size(
                        pos2(cx + col_w * 0.55, cy),
                        vec2(col_w * 0.45 - 4.0 * scale, row_h),
                    ),
                    11.0 * scale,
                    true,
                    alpha(fg, a),
                    2,
                    scale,
                );
            } else {
                text(
                    p,
                    &val,
                    Rect::from_min_size(pos2(cx, cy), vec2(col_w - 4.0 * scale, row_h)),
                    11.0 * scale,
                    true,
                    alpha(fg, a),
                    1,
                    scale,
                );
            }
        }
        if graph_h > 0.0 && self.hist_all[0].len() >= 2 {
            let gr = Rect::from_min_size(
                pos2(r.left() + 8.0 * scale, r.bottom() - graph_h - 6.0 * scale),
                vec2(w - 16.0 * scale, graph_h - 4.0 * scale),
            );
            let pts: Vec<Pos2> = self.hist_all[0]
                .iter()
                .rev()
                .take(30)
                .collect::<Vec<_>>()
                .into_iter()
                .rev()
                .enumerate()
                .map(|(i, v)| {
                    let n = self.hist_all[0].len().min(30).max(2);
                    let x = gr.left() + gr.width() * i as f32 / (n - 1) as f32;
                    let y = gr.bottom() - gr.height() * ((*v as f32 / 100.0).clamp(0.0, 1.0));
                    pos2(x, y)
                })
                .collect();
            if pts.len() >= 2 {
                p.add(Shape::line(pts, Stroke::new(1.5 * scale, alpha(fg, a))));
            }
        }
    }

    fn overlay_values(&self, m: &monitor::Metrics) -> [String; 12] {
        [
            "—".into(),
            "—".into(),
            "—".into(),
            format!("{:.0}", m.cpu),
            m.temp_cpu
                .map(|v| format!("{v:.0}"))
                .unwrap_or_else(|| "—".into()),
            format!("{}", m.cpu_freq_mhz),
            "—".into(),
            "—".into(),
            m.temp_gpu
                .map(|v| format!("{v:.0}"))
                .unwrap_or_else(|| "—".into()),
            format!("{:.0}", m.ram),
            m.temp_disk
                .map(|v| format!("{v:.0}"))
                .unwrap_or_else(|| "—".into()),
            "—".into(),
        ]
    }

    fn overlay_hud_height(&self, scale: f32) -> f32 {
        let o = &self.settings.overlay;
        let title_h = if o.compact { 0.0 } else { 20.0 * scale };
        let row_h = if o.compact {
            17.0 * scale
        } else {
            20.0 * scale
        };
        let shown = (0..12).filter(|i| o.show[*i]).count();
        let cols = if o.compact { 2 } else { 1 };
        let rows = ((shown + cols - 1) / cols).max(1);
        let graph_h = if o.graphs && !o.compact {
            46.0 * scale
        } else {
            0.0
        };
        title_h + rows as f32 * row_h + graph_h + 16.0 * scale
    }

    fn draw_main_overlay_if_enabled(&self, p: &Painter, t: &Theme, l: &Layout) {
        if !self.settings.overlay.enabled {
            return;
        }
        let o = &self.settings.overlay;
        let scale = match o.size {
            0 => 0.85,
            1 => 1.0,
            _ => 1.2,
        } * l.s;
        let w = if o.compact { 150.0 } else { 200.0 } * scale;
        let h = self.overlay_hud_height(scale);
        let top_off = l.head.height() + 8.0 * l.s;
        let bottom_off = l.foot.top() - h - 8.0 * l.s;
        let pos = match o.corner {
            0 => pos2(l.gauge[0].left(), top_off),
            1 => pos2(l.gauge[3].right() - w, top_off),
            2 => pos2(l.gauge[0].left(), bottom_off),
            _ => pos2(l.gauge[3].right() - w, bottom_off),
        };
        self.draw_overlay_hud(p, t, Rect::from_min_size(pos, vec2(w, h)), scale, 1.0);
    }
}

fn mini_switch(p: &Painter, t: &Theme, r: Rect, tv: f32, scale: f32) {
    let _ = scale;
    p.rect_filled(r, r.height() / 2.0, mix(t.card2, t.accent, tv));
    let q = r.height() / 2.0 - 3.0;
    let kx = r.left() + r.height() / 2.0 + tv * (r.width() - r.height());
    pixel_circle(p, pos2(kx, r.center().y), q, t.bg);
}

fn fmt_uptime(secs: f64) -> String {
    let s = secs.max(0.0) as u64;
    let d = s / 86400;
    let h = (s % 86400) / 3600;
    let m = (s % 3600) / 60;
    if d > 0 {
        format!("{d} д {h} ч")
    } else if h > 0 {
        format!("{h} ч {m} мин")
    } else {
        format!("{m} мин")
    }
}

// =====================================================================
//  ОКНА ПОДТВЕРЖДЕНИЯ, О ПРОГРАММЕ, ОВЕРЛЕЙ, ТОСТ
// =====================================================================
impl App {
    fn draw_modal(&mut self, ui: &mut Ui, p: &Painter, t: &Theme, l: &Layout) {
        let Some(modal) = self.modal.clone() else {
            return;
        };
        let s = l.s;
        let a = self.modal_a.max(0.01);
        p.rect_filled(
            Rect::from_min_size(Pos2::ZERO, vec2(l.w, l.h)),
            0.0,
            Color32::from_black_alpha((0.55 * 255.0 * self.modal_a) as u8),
        );
        match modal {
            Modal::Overlay => self.draw_overlay_modal(ui, p, t, l, a),
            _ => {
                let pw = (470.0 * s).min(l.w - 40.0 * s);
                let about = matches!(modal, Modal::About);
                let extra = if about { 78.0 * s } else { 0.0 };
                let (title, body, ok_text, cancel_text, danger) = match &modal {
                    Modal::About => (
                        format!("SysMon {APP_VER}"),
                        "Программа для мониторинга, диагностики и администрирования компьютера.\n\nRust-порт: eframe/egui · sysinfo · без сети.\n\nДобавлены температура CPU, плавный график, новый дизайн отчётов и настройки оверлея.".to_string(),
                        "Закрыть".to_string(),
                        "".to_string(),
                        false,
                    ),
                    Modal::Kill { pid, name } => (
                        "Завершить процесс?".into(),
                        format!("«{name}» (PID {pid}).\nНесохранённые данные в этом процессе будут потеряны."),
                        "Завершить".into(),
                        "Отмена".into(),
                        true,
                    ),
                    Modal::Clean { count, bytes, path } => (
                        "Очистить временные файлы?".into(),
                        format!("Папка: {path}\nНайдено файлов старше 7 дней: {count} ({:.1} МБ).\nУдалить их?", *bytes as f64 / 1_048_576.0),
                        "Удалить".into(),
                        "Отмена".into(),
                        true,
                    ),
                    Modal::Overlay => unreachable!(),
                };
                let body_w = pw - 52.0 * s;
                let body_h = wrap_h(p, &body, body_w, 13.5 * s, false, s);
                let ph = 26.0 * s
                    + extra
                    + 28.0 * s
                    + 10.0 * s
                    + body_h
                    + 26.0 * s
                    + 40.0 * s
                    + 22.0 * s;
                let cx = l.w / 2.0;
                let cy = l.h / 2.0;
                let pr = Rect::from_center_size(pos2(cx, cy), vec2(pw, ph));
                let sc = 0.94 + 0.06 * a;
                let draw_rect = Rect::from_center_size(pr.center(), pr.size() * sc);
                for k in (1..=5).rev() {
                    let o = k as f32 * 3.0 * s;
                    p.rect_filled(
                        Rect::from_min_size(
                            pos2(draw_rect.left() - o * 0.5, draw_rect.top() + o * 0.6),
                            draw_rect.size() + vec2(o, o),
                        ),
                        18.0 * s + o,
                        alpha(Color32::BLACK, 0.10 * self.modal_a),
                    );
                }
                p.rect_filled(draw_rect, 18.0 * s, t.card);
                p.rect_stroke(draw_rect, 18.0 * s, Stroke::new(1.0_f32, t.line));
                let mut ty = draw_rect.top() + 24.0 * s;
                if about {
                    logo_mark(
                        p,
                        pos2(draw_rect.center().x - 28.0 * s, ty),
                        56.0 * s,
                        t.accent,
                        0,
                    );
                    ty += 70.0 * s;
                }
                text(
                    p,
                    &title,
                    Rect::from_min_size(
                        pos2(draw_rect.left() + 26.0 * s, ty),
                        vec2(pw - 52.0 * s, 28.0 * s),
                    ),
                    18.0 * s,
                    true,
                    t.text,
                    if about { 1 } else { 0 },
                    s,
                );
                ty += 38.0 * s;
                text_wrap(
                    p,
                    &body,
                    pos2(draw_rect.left() + 26.0 * s, ty),
                    body_w,
                    13.5 * s,
                    false,
                    t.dim,
                    s,
                );
                let by = draw_rect.bottom() - 22.0 * s - 38.0 * s;
                let ok_w = 132.0 * s;
                let cancel_w = 112.0 * s;
                let (ok_rect, cancel_rect) = if about {
                    (
                        Rect::from_min_size(
                            pos2(draw_rect.center().x - ok_w / 2.0, by),
                            vec2(ok_w, 38.0 * s),
                        ),
                        Rect::ZERO,
                    )
                } else {
                    let ok = Rect::from_min_size(
                        pos2(draw_rect.right() - 26.0 * s - ok_w, by),
                        vec2(ok_w, 38.0 * s),
                    );
                    let cancel = Rect::from_min_size(
                        pos2(ok.left() - 10.0 * s - cancel_w, by),
                        vec2(cancel_w, 38.0 * s),
                    );
                    (ok, cancel)
                };
                let ok_resp = ui.interact(ok_rect, ui.id().with("modal_ok"), Sense::click());
                draw_button(
                    p,
                    t,
                    ok_rect,
                    &ok_text,
                    if danger { 2 } else { 0 },
                    true,
                    ok_resp.hovered(),
                    ok_resp.is_pointer_button_down_on(),
                    s,
                );
                if ok_resp.clicked() {
                    self.pending.push(Action::Btn(Btn::ModalOk));
                }
                if !about {
                    let c_resp =
                        ui.interact(cancel_rect, ui.id().with("modal_cancel"), Sense::click());
                    draw_button(
                        p,
                        t,
                        cancel_rect,
                        &cancel_text,
                        1,
                        true,
                        c_resp.hovered(),
                        c_resp.is_pointer_button_down_on(),
                        s,
                    );
                    if c_resp.clicked() {
                        self.pending.push(Action::Btn(Btn::ModalCancel));
                    }
                }
            }
        }
    }

    fn draw_overlay_modal(&mut self, ui: &mut Ui, p: &Painter, t: &Theme, l: &Layout, a: f32) {
        let s = l.s;
        let pw = (650.0 * s).min(l.w - 24.0 * s);
        let ph = (540.0 * s).min(l.h - 20.0 * s);
        let pr =
            Rect::from_center_size(pos2(l.w / 2.0, l.h / 2.0), vec2(pw, ph) * (0.97 + 0.03 * a));
        for k in (1..=4).rev() {
            let o = k as f32 * 3.0 * s;
            p.rect_filled(
                Rect::from_min_size(
                    pos2(pr.left() - o * 0.5, pr.top() + o * 0.6),
                    pr.size() + vec2(o, o),
                ),
                18.0 * s + o,
                alpha(Color32::BLACK, 0.10 * self.modal_a),
            );
        }
        p.rect_filled(pr, 0.0, t.card);
        p.rect_stroke(pr, 0.0, Stroke::new(2.0_f32, t.line));
        let pad = 20.0 * s;
        let x = pr.left() + pad;
        let w = pr.width() - 2.0 * pad;
        let mut y = pr.top() + 16.0 * s;
        text(
            p,
            "НАСТРОЙКИ ОВЕРЛЕЯ",
            Rect::from_min_size(pos2(x, y), vec2(w, 24.0 * s)),
            15.0 * s,
            true,
            t.text,
            0,
            s,
        );
        y += 34.0 * s;
        // включение и живой предпросмотр
        let en_r = Rect::from_min_size(pos2(x, y), vec2(w, 30.0 * s));
        text(
            p,
            "Показывать HUD поверх окна",
            Rect::from_min_size(pos2(x, y), vec2(w - 70.0 * s, 30.0 * s)),
            13.5 * s,
            true,
            t.text,
            0,
            s,
        );
        let sw = Rect::from_min_size(
            pos2(x + w - 48.0 * s, y + 4.0 * s),
            vec2(46.0 * s, 24.0 * s),
        );
        let resp = ui.interact(sw, ui.id().with("ovl_enabled"), Sense::click());
        mini_switch(
            p,
            t,
            sw,
            if self.settings.overlay.enabled {
                1.0
            } else {
                0.0
            },
            s,
        );
        if resp.clicked() {
            self.pending.push(Action::OverlayToggleEnabled);
        }
        let _ = en_r;
        y += 38.0 * s;
        let top_row_y = y;
        let top_row_h = 176.0 * s;
        // предпросмотр
        let prev_h = 146.0 * s;
        let prev = Rect::from_min_size(pos2(x, y), vec2(w * 0.52, prev_h));
        p.rect_filled(prev, 0.0, t.card2);
        p.rect_stroke(prev, 0.0, Stroke::new(1.0_f32, t.line));
        text(
            p,
            "ПРЕДПРОСМОТР",
            Rect::from_min_size(
                pos2(prev.left() + 8.0 * s, prev.top() + 4.0 * s),
                vec2(prev.width() - 16.0 * s, 14.0 * s),
            ),
            9.0 * s,
            true,
            t.dim,
            0,
            s,
        );
        let m = &self.snap.metrics;
        let vals = self.overlay_values(m);
        let mut py = prev.top() + 20.0 * s;
        let shown: Vec<usize> = (0..12).filter(|i| self.settings.overlay.show[*i]).collect();
        for (k, idx) in shown.iter().enumerate().take(6) {
            let _ = k;
            let row = Rect::from_min_size(
                pos2(prev.left() + 8.0 * s, py),
                vec2(prev.width() - 16.0 * s, 18.0 * s),
            );
            if self.settings.overlay.labels {
                text(p, OVERLAY_NAMES[*idx], row, 10.5 * s, false, t.dim, 0, s);
                text(
                    p,
                    &format!("{}{}", vals[*idx], OVERLAY_UNITS[*idx]),
                    row,
                    11.0 * s,
                    true,
                    t.text,
                    2,
                    s,
                );
            } else {
                text(
                    p,
                    &format!("{}{}", vals[*idx], OVERLAY_UNITS[*idx]),
                    row,
                    11.0 * s,
                    true,
                    t.text,
                    1,
                    s,
                );
            }
            py += 20.0 * s;
        }
        if shown.len() > 6 {
            text(
                p,
                &format!("…ещё {}", shown.len() - 6),
                Rect::from_min_size(
                    pos2(prev.left() + 8.0 * s, py),
                    vec2(prev.width() - 16.0 * s, 16.0 * s),
                ),
                10.0 * s,
                false,
                t.dim,
                0,
                s,
            );
        }
        // правый блок: пресеты положения/размера/периода
        let rx = x + w * 0.55;
        let rw = w * 0.45;
        let mut ry = y;
        let seg_click = |ui: &mut Ui,
                         rect: Rect,
                         label: &str,
                         selected: bool,
                         id: (&'static str, usize)|
         -> bool {
            let resp = ui.interact(rect, ui.id().with(id), Sense::click());
            let fill_c = if selected { t.accent } else { t.card2 };
            let txt_c = if selected { t.bg } else { t.text };
            p.rect_filled(rect, 0.0, fill_c);
            p.rect_stroke(rect, 0.0, Stroke::new(1.5_f32, t.line));
            text(p, label, rect, 10.5 * s, true, txt_c, 1, s);
            resp.clicked()
        };
        text(
            p,
            "УГОЛ ЭКРАНА",
            Rect::from_min_size(pos2(rx, ry), vec2(rw, 14.0 * s)),
            9.0 * s,
            true,
            t.dim,
            0,
            s,
        );
        ry += 16.0 * s;
        let labels = [
            "Слева сверху",
            "Справа сверху",
            "Слева снизу",
            "Справа снизу",
        ];
        for i in 0..4 {
            let cx = rx + (i % 2) as f32 * (rw / 2.0 + 2.0 * s);
            let cy = ry + (i / 2) as f32 * (24.0 * s + 3.0 * s);
            let rr = Rect::from_min_size(pos2(cx, cy), vec2(rw / 2.0 - 2.0 * s, 24.0 * s));
            if seg_click(
                ui,
                rr,
                labels[i],
                self.settings.overlay.corner == i as u8,
                ("corner", i),
            ) {
                self.pending.push(Action::OverlayCorner(i as u8));
            }
        }
        ry += 54.0 * s;
        text(
            p,
            "РАЗМЕР",
            Rect::from_min_size(pos2(rx, ry), vec2(rw, 14.0 * s)),
            9.0 * s,
            true,
            t.dim,
            0,
            s,
        );
        ry += 16.0 * s;
        let sizes = ["Маленький", "Средний", "Крупный"];
        for i in 0..3 {
            let rr = Rect::from_min_size(
                pos2(rx + i as f32 * (rw / 3.0), ry),
                vec2(rw / 3.0 - 2.0 * s, 24.0 * s),
            );
            if seg_click(
                ui,
                rr,
                sizes[i],
                self.settings.overlay.size == i as u8,
                ("size", i),
            ) {
                self.pending.push(Action::OverlaySize(i as u8));
            }
        }
        ry += 32.0 * s;
        text(
            p,
            "ОБНОВЛЕНИЕ",
            Rect::from_min_size(pos2(rx, ry), vec2(rw, 14.0 * s)),
            9.0 * s,
            true,
            t.dim,
            0,
            s,
        );
        ry += 16.0 * s;
        let periods = [("0.5 с", 500u16), ("1 с", 1000), ("2 с", 2000)];
        for i in 0..3 {
            let rr = Rect::from_min_size(
                pos2(rx + i as f32 * (rw / 3.0), ry),
                vec2(rw / 3.0 - 2.0 * s, 24.0 * s),
            );
            if seg_click(
                ui,
                rr,
                periods[i].0,
                self.settings.overlay.period == periods[i].1,
                ("period", i),
            ) {
                self.pending.push(Action::OverlayPeriod(periods[i].1));
            }
        }
        // слайдер непрозрачности
        ry += 32.0 * s;
        let op = self.settings.overlay.opacity;
        text(
            p,
            &format!("ПРОЗРАЧНОСТЬ · {op}%"),
            Rect::from_min_size(pos2(rx, ry), vec2(rw, 14.0 * s)),
            9.0 * s,
            true,
            t.dim,
            0,
            s,
        );
        ry += 16.0 * s;
        let sl = Rect::from_min_size(pos2(rx, ry + 6.0 * s), vec2(rw, 14.0 * s));
        let sresp = ui.interact(
            sl.expand(4.0 * s),
            ui.id().with("ovl_opacity"),
            Sense::click_and_drag(),
        );
        if sresp.dragged() || sresp.clicked() || self.drag_opacity {
            if let Some(pos) = ui.input(|i| i.pointer.interact_pos()) {
                if self.drag_opacity || sresp.dragged() || sresp.clicked() {
                    let f = ((pos.x - sl.left()) / sl.width()).clamp(0.0, 1.0);
                    let v = (40.0 + f * 60.0).round() as u8;
                    if v != self.settings.overlay.opacity {
                        self.pending.push(Action::OverlayOpacity(v));
                    }
                }
            }
        }
        self.drag_opacity = sresp.dragged();
        p.rect_filled(
            Rect::from_min_size(
                pos2(sl.left(), sl.center().y - 3.0 * s),
                vec2(sl.width(), 6.0 * s),
            ),
            3.0 * s,
            t.card2,
        );
        let f = (op as f32 - 40.0) / 60.0;
        p.rect_filled(
            Rect::from_min_size(
                pos2(sl.left(), sl.center().y - 3.0 * s),
                vec2(sl.width() * f, 6.0 * s),
            ),
            3.0 * s,
            t.accent,
        );
        pixel_circle(
            p,
            pos2(sl.left() + sl.width() * f, sl.center().y),
            7.0 * s,
            t.bg,
        );
        p.rect_stroke(
            Rect::from_center_size(
                pos2(sl.left() + sl.width() * f, sl.center().y),
                vec2(14.0 * s, 14.0 * s),
            ),
            0.0,
            Stroke::new(2.0_f32, t.text),
        );
        // метрики
        y = top_row_y + top_row_h + 4.0 * s;
        text(
            p,
            "ПОКАЗЫВАТЬ В ОВЕРЛЕЕ",
            Rect::from_min_size(pos2(x, y), vec2(w, 14.0 * s)),
            9.0 * s,
            true,
            t.dim,
            0,
            s,
        );
        y += 18.0 * s;
        let col_w = (w - 16.0 * s) / 2.0;
        for i in 0..12 {
            let cx = x + (i / 6) as f32 * (col_w + 16.0 * s);
            let cy = y + (i % 6) as f32 * (22.0 * s);
            let row = Rect::from_min_size(pos2(cx, cy), vec2(col_w, 20.0 * s));
            let resp = ui.interact(row, ui.id().with(("ovl_metric", i)), Sense::click());
            if resp.hovered() {
                ui.ctx().set_cursor_icon(CursorIcon::PointingHand);
            }
            p.rect_filled(
                Rect::from_min_size(pos2(cx, cy + 3.0 * s), vec2(14.0 * s, 14.0 * s)),
                0.0,
                if self.settings.overlay.show[i] {
                    t.accent
                } else {
                    t.card2
                },
            );
            p.rect_stroke(
                Rect::from_min_size(pos2(cx, cy + 3.0 * s), vec2(14.0 * s, 14.0 * s)),
                0.0,
                Stroke::new(1.5_f32, t.line),
            );
            if self.settings.overlay.show[i] {
                let ck = [
                    pos2(cx + 2.6 * s, cy + 10.0 * s),
                    pos2(cx + 5.8 * s, cy + 13.0 * s),
                    pos2(cx + 11.2 * s, cy + 7.0 * s),
                ];
                p.add(Shape::line(ck.to_vec(), Stroke::new(1.8 * s, t.bg)));
            }
            text(
                p,
                OVERLAY_NAMES[i],
                Rect::from_min_size(pos2(cx + 20.0 * s, cy), vec2(col_w - 22.0 * s, 20.0 * s)),
                11.5 * s,
                false,
                t.text,
                0,
                s,
            );
            if resp.clicked() {
                self.pending.push(Action::OverlayMetric(i));
            }
        }
        y += 6.0 * 22.0 * s + 4.0 * s;
        // переключатели
        let mut tx = x;
        let toggles = [
            (
                "График",
                self.settings.overlay.graphs,
                Action::OverlayGraphs,
            ),
            (
                "Компактно",
                self.settings.overlay.compact,
                Action::OverlayCompact,
            ),
            (
                "Подписи",
                self.settings.overlay.labels,
                Action::OverlayLabels,
            ),
        ];
        for (i, (label, on, act)) in toggles.into_iter().enumerate() {
            let rr = Rect::from_min_size(pos2(tx, y), vec2(150.0 * s, 22.0 * s));
            let resp = ui.interact(rr, ui.id().with(("ovl_tog", i)), Sense::click());
            let sw = Rect::from_min_size(pos2(tx, y + 1.0 * s), vec2(38.0 * s, 20.0 * s));
            mini_switch(p, t, sw, if on { 1.0 } else { 0.0 }, s);
            text(
                p,
                label,
                Rect::from_min_size(pos2(tx + 44.0 * s, y), vec2(100.0 * s, 22.0 * s)),
                11.5 * s,
                false,
                t.text,
                0,
                s,
            );
            if resp.clicked() {
                self.pending.push(act);
            }
            tx += 160.0 * s;
        }
        // нижние кнопки
        let reset_r = Rect::from_min_size(
            pos2(x, pr.bottom() - 16.0 * s - 32.0 * s),
            vec2(130.0 * s, 32.0 * s),
        );
        let done_r = Rect::from_min_size(
            pos2(
                pr.right() - pad - 130.0 * s,
                pr.bottom() - 16.0 * s - 32.0 * s,
            ),
            vec2(130.0 * s, 32.0 * s),
        );
        let rresp = ui.interact(reset_r, ui.id().with("ovl_reset"), Sense::click());
        draw_button(
            p,
            t,
            reset_r,
            "Сбросить",
            1,
            true,
            rresp.hovered(),
            rresp.is_pointer_button_down_on(),
            s,
        );
        if rresp.clicked() {
            self.pending.push(Action::OverlayReset);
        }
        let dresp = ui.interact(done_r, ui.id().with("ovl_done"), Sense::click());
        draw_button(
            p,
            t,
            done_r,
            "Готово",
            0,
            true,
            dresp.hovered(),
            dresp.is_pointer_button_down_on(),
            s,
        );
        if dresp.clicked() {
            self.pending.push(Action::OverlayClose);
        }
        text(
            p,
            "FPS в Linux-версии недоступен без перехвата кадров; остальные датчики — реальные.",
            Rect::from_min_size(
                pos2(reset_r.right() + 12.0 * s, reset_r.top()),
                vec2(done_r.left() - reset_r.right() - 24.0 * s, 32.0 * s),
            ),
            9.5 * s,
            false,
            t.dim,
            0,
            s,
        );
    }

    fn draw_toast(&self, p: &Painter, t: &Theme, l: &Layout) {
        let Some(txt) = &self.toast_text else {
            return;
        };
        let Some(start) = self.toast_start else {
            return;
        };
        let age = start.elapsed().as_secs_f32();
        if age > 3.2 {
            return;
        }
        let a = if age < 0.12 {
            age / 0.12
        } else if age > 2.9 {
            ((3.2 - age) / 0.3).clamp(0.0, 1.0)
        } else {
            1.0
        };
        let s = l.s;
        let tw = (text_w(p, txt, 13.0 * s, true, s) + 48.0 * s).min(l.w - 40.0 * s);
        let th = 42.0 * s;
        let x = (l.w - tw) / 2.0;
        let y = l.h - 26.0 * s - th - 16.0 * s + (1.0 - a) * 18.0 * s;
        let r = Rect::from_min_size(pos2(x, y), vec2(tw, th));
        for k in (1..=3).rev() {
            let o = k as f32 * 2.5 * s;
            p.rect_filled(
                Rect::from_min_size(
                    pos2(r.left() - o * 0.5, r.top() + o * 0.6),
                    r.size() + vec2(o, o),
                ),
                th / 2.0 + o / 2.0,
                alpha(Color32::BLACK, 0.12 * a),
            );
        }
        p.rect_filled(r, th / 2.0, alpha(Color32::from_rgb(0x0A, 0x0A, 0x0A), a));
        pixel_circle(
            p,
            pos2(r.left() + 20.0 * s, r.center().y),
            4.5 * s,
            alpha(Color32::WHITE, a),
        );
        text(
            p,
            txt,
            Rect::from_min_size(pos2(r.left() + 32.0 * s, r.top()), vec2(tw - 44.0 * s, th)),
            13.0 * s,
            true,
            alpha(Color32::WHITE, a),
            0,
            s,
        );
        let _ = t;
    }
}

// =====================================================================
//  КЛАВИАТУРА И ГЛАВНЫЙ ЦИКЛ
// =====================================================================
impl App {
    fn handle_keyboard(&mut self, ctx: &egui::Context, l: &Layout) {
        let (esc, enter, tab, up, down, tkey, f5, del, ctrl, plus, minus, zero) = ctx.input(|i| {
            (
                i.key_pressed(egui::Key::Escape),
                i.key_pressed(egui::Key::Enter),
                i.key_pressed(egui::Key::Tab),
                i.key_pressed(egui::Key::ArrowUp),
                i.key_pressed(egui::Key::ArrowDown),
                i.key_pressed(egui::Key::T),
                i.key_pressed(egui::Key::F5),
                i.key_pressed(egui::Key::Delete),
                i.modifiers.ctrl,
                i.key_pressed(egui::Key::Plus) || i.key_pressed(egui::Key::Equals),
                i.key_pressed(egui::Key::Minus),
                i.key_pressed(egui::Key::Num0) || i.key_pressed(egui::Key::Num0),
            )
        });
        if self.modal.is_some() {
            if esc {
                if matches!(self.modal, Some(Modal::Overlay)) {
                    self.pending.push(Action::OverlayClose);
                } else {
                    self.pending.push(Action::Btn(Btn::ModalCancel));
                }
            } else if enter && matches!(self.modal, Some(Modal::About)) {
                self.pending.push(Action::Btn(Btn::ModalOk));
            }
            return;
        }
        if tab {
            let next = (self.adv_tab + 1) % 3;
            self.pending.push(Action::Btn(Btn::Tab(next)));
        }
        if tkey {
            self.pending.push(Action::Btn(Btn::Theme));
        }
        if f5 {
            self.pending.push(Action::Btn(Btn::Refresh));
        }
        if del {
            self.pending.push(Action::Btn(Btn::Kill));
        }
        if ctrl {
            if plus {
                self.pending.push(Action::Btn(Btn::Zoom));
            } else if minus {
                let n = ZOOMS.len();
                let cur = ZOOMS
                    .iter()
                    .position(|z| *z == self.settings.zoom)
                    .unwrap_or(0);
                self.settings.zoom = ZOOMS[(cur + n - 1) % n];
                let _ = self.settings.save();
            } else if zero {
                self.settings.zoom = 0;
                let _ = self.settings.save();
            }
        }
        if up || down {
            let n = self.snap.procs.len();
            if n > 0 {
                let cur = self
                    .sel_pid
                    .and_then(|pid| self.snap.procs.iter().position(|p| p.pid == pid));
                let next = match (cur, down) {
                    (Some(i), true) => (i + 1).min(n - 1),
                    (Some(i), false) => i.saturating_sub(1),
                    (None, true) => 0,
                    (None, false) => 0,
                };
                self.sel_pid = Some(self.snap.procs[next].pid);
                self.ensure_row_visible(l.plist.height(), next, l.s);
            }
        }
    }
}

impl eframe::App for App {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        // приём нового снимка от фонового потока
        let fresh = { self.shared.lock().unwrap().clone() };
        if fresh.version != self.last_version {
            self.apply_snapshot(fresh);
        }
        self.process_events();
        // тост: убираем по истечении 3.2 с
        if let Some(t0) = self.toast_start {
            if t0.elapsed().as_secs_f32() > 3.2 {
                self.toast_text = None;
                self.toast_start = None;
            }
        }
        let dt = nice_dt(ctx.input(|i| i.stable_dt));
        let anim = self.step_animations(dt);

        let mut panel_l: Option<Layout> = None;
        egui::CentralPanel::default()
            .frame(egui::Frame::none().fill(self.theme().bg))
            .show(ctx, |ui| {
                let full = ui.max_rect();
                let l = Layout::compute(full.width(), full.height(), self.settings.zoom);
                let t = self.theme();
                let p = ui.painter().clone();
                // фон
                p.rect_filled(full, 0.0, t.bg);
                // карточки (как в C++: фон и рамки)
                for i in 0..4 {
                    draw_card(&p, l.gauge[i], &t, false);
                }
                draw_card(&p, l.score, &t, false);
                draw_card(&p, l.chart, &t, false);
                draw_card(&p, l.procs, &t, false);
                draw_card(&p, l.adv, &t, false);
                let active = self.modal.is_none();
                // клавиатура (до отрисовки, чтобы действие применилось в этом же кадре)
                self.handle_keyboard(ctx, &l);
                let mut ui_actions: Vec<Action> = Vec::new();
                let _ = &mut ui_actions;
                self.draw_header(ui, &p, &t, &l, active);
                for i in 0..4 {
                    self.draw_gauge(&p, &t, &l, i);
                }
                self.draw_score(&p, &t, &l);
                self.draw_chart(&p, &t, &l);
                self.draw_processes(ui, &p, &t, &l, active);
                self.draw_advice(ui, &p, &t, &l, active);
                self.draw_footer(&p, &t, &l);
                self.draw_main_overlay_if_enabled(&p, &t, &l);
                if self.appear_t < 1.0 {
                    let a = (1.0 - self.appear_t).clamp(0.0, 1.0);
                    p.rect_filled(full, 0.0, alpha(t.bg, a));
                }
                self.draw_modal(ui, &p, &t, &l);
                self.draw_toast(&p, &t, &l);
                panel_l = Some(l);
            });

        // действия, накопленные при отрисовке
        let acts = std::mem::take(&mut self.pending);
        if let Some(l) = &panel_l {
            for a in acts {
                self.handle_action(a, ctx, l);
            }
        } else {
            self.pending = acts;
        }

        let toast_active = self.toast_start.is_some();
        let modal_anim = self.modal.is_some() && self.modal_a < 1.0;
        if anim || modal_anim {
            // ~30 кадров/с достаточно для плавных колец и графика и заметно легче для CPU
            ctx.request_repaint_after(Duration::from_millis(32));
        } else if toast_active {
            ctx.request_repaint_after(Duration::from_millis(80));
        } else if let Some(t0) = self.toast_start {
            let _ = t0;
            ctx.request_repaint_after(Duration::from_millis(200));
        }
    }
}

impl Drop for App {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Relaxed);
        let _ = self.settings.save();
    }
}

fn run_cli_report() -> eframe::Result<()> {
    // Автономная генерация отчёта из командной строки: sysmon --report
    let ctx = egui::Context::default();
    let shared = Arc::new(Mutex::new(Snapshot::default()));
    let stop = Arc::new(AtomicBool::new(false));
    let wake = Arc::new(AtomicBool::new(false));
    monitor::start_worker(ctx, shared.clone(), stop.clone(), wake);
    let t0 = Instant::now();
    loop {
        let ver = shared.lock().unwrap().version;
        if ver >= 2 || t0.elapsed() > Duration::from_secs(4) {
            break;
        }
        std::thread::sleep(Duration::from_millis(100));
    }
    let snap = shared.lock().unwrap().clone();
    stop.store(true, Ordering::Relaxed);
    let diag = diagnose(&snap.metrics);
    let hist = [
        snap.metrics.cpu,
        snap.metrics.ram,
        snap.metrics.swap,
        snap.metrics.disk,
    ];
    let seed = |v: f64| -> Vec<f64> { (0..12).map(|i| v * (0.85 + 0.015 * i as f64)).collect() };
    match report::generate(
        &snap,
        &diag,
        &seed(hist[0]),
        &seed(hist[1]),
        &seed(hist[2]),
        &seed(hist[3]),
    ) {
        Ok(files) => {
            println!("HTML: {}", files.html.display());
            println!("CSV:  {}", files.csv.display());
            println!("Оценка: {} ({})", diag.score, diag.status());
        }
        Err(e) => {
            eprintln!("Ошибка: {e}");
            std::process::exit(2);
        }
    }
    Ok(())
}

fn main() -> eframe::Result<()> {
    if std::env::args().any(|a| a == "--version") {
        println!("SysMon {APP_VER} (Rust)");
        return Ok(());
    }
    if std::env::args().any(|a| a == "--report") {
        return run_cli_report();
    }
    let opts = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_title("SysMon — мониторинг и администрирование")
            .with_inner_size([1152.0, 766.0])
            .with_min_inner_size([900.0, 600.0]),
        ..Default::default()
    };
    eframe::run_native("SysMon", opts, Box::new(|cc| Box::new(App::new(cc))))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn scale_and_layout_fit_default_window() {
        let s = compute_scale(1152.0, 766.0, 0);
        assert!((s - 0.95).abs() < 0.01, "s={s}");
        let l = Layout::compute(1152.0, 766.0, 0);
        assert!(l.procs.bottom() <= l.foot.top() + 1.0);
        assert!(l.adv.right() <= 1152.0);
        assert!(l.tabs[0].width() > 0.0);
    }

    #[test]
    fn overlay_defaults_and_roundtrip() {
        let o = OverlaySettings::default();
        assert!(!o.enabled);
        assert!(o.show[0] && o.show[3] && o.show[9]);
        assert_eq!(o.corner, 1);
        assert_eq!(o.opacity, 85);
    }
}
