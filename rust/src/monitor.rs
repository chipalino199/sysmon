//! Сбор показателей, диагностика, список процессов, очистка temp и автозагрузка.
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, SystemTime};

use sysinfo::{Components, Disks, ProcessesToUpdate, System};

pub const TH: [[f64; 2]; 4] = [[70.0, 90.0], [75.0, 90.0], [40.0, 70.0], [80.0, 92.0]];

#[derive(Clone, Debug, Default)]
pub struct ProcInfo {
    pub pid: u32,
    pub name: String,
    pub cpu: f32,
    pub mem: u64,
    pub threads: u32,
}

#[derive(Clone, Debug, Default)]
pub struct AutoItem {
    pub name: String,
    pub cmd: String,
    pub enabled: bool,
    pub path: PathBuf,
}

#[derive(Clone, Debug, Default)]
pub struct Metrics {
    pub cpu: f64,
    pub ram: f64,
    pub swap: f64,
    pub disk: f64,
    pub temp_cpu: Option<f64>,
    pub temp_disk: Option<f64>,
    pub temp_gpu: Option<f64>,
    pub cpu_freq_mhz: u64,
    pub total_gb: f64,
    pub free_disk_gb: f64,
    pub disk_total_gb: f64,
    pub disk_name: String,
    pub uptime_h: f64,
    pub host: String,
    pub os: String,
    pub cpu_model: String,
    pub cores: usize,
    pub core_load: Vec<f64>,
    pub net_down: f64,
    pub net_up: f64,
    pub battery: Option<u8>,
    pub on_ac: bool,
    pub load_avg: (f64, f64, f64),
}

#[derive(Clone, Debug, Default)]
pub struct Snapshot {
    pub version: u64,
    pub metrics: Metrics,
    pub procs: Vec<ProcInfo>,
    pub top_cpu: Vec<ProcInfo>,
    pub autostart: Vec<AutoItem>,
}

#[derive(Clone, Debug)]
pub struct Advice {
    pub level: u8,
    pub title: String,
    pub text: String,
}

#[derive(Clone, Debug, Default)]
pub struct Diagnosis {
    pub score: i32,
    pub levels: [u8; 4],
    pub advices: Vec<Advice>,
}

impl Diagnosis {
    pub fn status(&self) -> &'static str {
        if self.score >= 85 {
            "Отлично"
        } else if self.score >= 60 {
            "Нормально"
        } else {
            "Требуется внимание"
        }
    }
    pub fn level(&self) -> u8 {
        if self.score >= 85 {
            0
        } else if self.score >= 60 {
            1
        } else {
            2
        }
    }
    pub fn status_long(&self) -> &'static str {
        if self.score >= 85 {
            "ОТЛИЧНО"
        } else if self.score >= 60 {
            "НОРМАЛЬНО"
        } else {
            "ТРЕБУЕТСЯ ВНИМАНИЕ"
        }
    }
}

fn level_of(v: f64, th: [f64; 2]) -> u8 {
    if v >= th[1] {
        2
    } else if v >= th[0] {
        1
    } else {
        0
    }
}

/// Правила диагностики полностью совпадают с C++-версией: 100 − 10/25/5.
pub fn diagnose(m: &Metrics) -> Diagnosis {
    let mut d = Diagnosis {
        score: 100,
        levels: [0; 4],
        advices: Vec::new(),
    };
    let vals = [m.cpu, m.ram, m.swap, m.disk];
    let names = [
        "Нагрузка процессора",
        "Оперативная память",
        "Виртуальная память",
        "Диск",
    ];
    let warn_txt = [
        "Посмотрите «тяжёлые» процессы в списке.",
        "Закройте лишние программы и вкладки браузера.",
        "Система начала активно использовать диск вместо ОЗУ.",
        "Нажмите «Очистить temp», чтобы освободить место.",
    ];
    let crit_txt = [
        "Завершите зависшие процессы, проверьте ПК антивирусом.",
        "Памяти не хватает: закройте приложения или добавьте ОЗУ.",
        "Сильное замедление из-за нехватки памяти.",
        "Диск почти заполнен — удалите ненужные файлы.",
    ];
    for i in 0..4 {
        let lvl = level_of(vals[i], TH[i]);
        d.levels[i] = lvl;
        if lvl == 2 {
            d.score -= 25;
            d.advices.push(Advice {
                level: 2,
                title: format!("{}: {:.0}%", names[i], vals[i]),
                text: crit_txt[i].to_string(),
            });
        } else if lvl == 1 {
            d.score -= 10;
            d.advices.push(Advice {
                level: 1,
                title: format!("{}: {:.0}%", names[i], vals[i]),
                text: warn_txt[i].to_string(),
            });
        }
    }
    if m.uptime_h > 24.0 * 14.0 {
        d.score -= 5;
        d.advices.push(Advice {
            level: 0,
            title: "Давно не было перезагрузки".into(),
            text: format!("Компьютер работает {:.0} ч без перезагрузки. Перезагрузите его, чтобы применились обновления.", m.uptime_h),
        });
    }
    if d.score < 0 {
        d.score = 0;
    }
    d
}

fn read_trim(path: &Path) -> Option<String> {
    fs::read_to_string(path).ok().map(|s| s.trim().to_string())
}

fn read_sysfs_temps() -> (Option<f64>, Option<f64>, Option<f64>) {
    let mut cpu: Option<f64> = None;
    let mut disk: Option<f64> = None;
    let mut gpu: Option<f64> = None;
    if let Ok(rd) = fs::read_dir("/sys/class/hwmon") {
        for e in rd.flatten() {
            let p = e.path();
            let name = read_trim(&p.join("name"))
                .unwrap_or_default()
                .to_ascii_lowercase();
            let mut max_t: Option<f64> = None;
            for f in fs::read_dir(&p).into_iter().flatten().flatten() {
                let fnm = f.file_name().to_string_lossy().to_string();
                if fnm.starts_with("temp") && fnm.ends_with("_input") {
                    if let Some(v) = read_trim(&f.path()).and_then(|s| s.parse::<f64>().ok()) {
                        let c = v / 1000.0;
                        if (-40.0..=150.0).contains(&c) {
                            max_t = Some(max_t.map_or(c, |x: f64| x.max(c)));
                        }
                    }
                }
            }
            let Some(t) = max_t else {
                continue;
            };
            if name.contains("coretemp")
                || name.contains("k10temp")
                || name.contains("zenpower")
                || name.contains("cpu")
            {
                cpu = Some(cpu.map_or(t, |x: f64| x.max(t)));
            } else if name.contains("nvme") || name.contains("drivetemp") || name.contains("sata") {
                disk = Some(disk.map_or(t, |x: f64| x.max(t)));
            } else if name.contains("amdgpu")
                || name.contains("nouveau")
                || name.contains("i915")
                || name.contains("radeon")
            {
                gpu = Some(gpu.map_or(t, |x: f64| x.max(t)));
            }
        }
    }
    // запасной вариант: thermal_zone
    if let Ok(rd) = fs::read_dir("/sys/class/thermal") {
        for e in rd.flatten() {
            let nm = e.file_name().to_string_lossy().to_string();
            if !nm.starts_with("thermal_zone") {
                continue;
            }
            let p = e.path();
            let typ = read_trim(&p.join("type"))
                .unwrap_or_default()
                .to_ascii_lowercase();
            let t = read_trim(&p.join("temp"))
                .and_then(|s| s.parse::<f64>().ok())
                .map(|v| v / 1000.0);
            let Some(t) = t.filter(|c| (-40.0..=150.0).contains(c)) else {
                continue;
            };
            if typ.contains("x86_pkg_temp") || typ.contains("cpu") || typ.contains("soc") {
                cpu = Some(cpu.map_or(t, |x: f64| x.max(t)));
            } else if typ.contains("nvme") {
                disk = Some(disk.map_or(t, |x: f64| x.max(t)));
            }
        }
    }
    (cpu, disk, gpu)
}

fn components_temps(comps: &Components) -> (Option<f64>, Option<f64>, Option<f64>) {
    let mut cpu: Option<f64> = None;
    let mut disk: Option<f64> = None;
    let mut gpu: Option<f64> = None;
    let mut any: Option<f64> = None;
    for c in comps.list() {
        let Some(t) = c.temperature() else {
            continue;
        };
        let t = t as f64;
        any = Some(any.map_or(t, |x: f64| x.max(t)));
        let l = c.label().to_ascii_lowercase();
        if l.contains("coretemp")
            || l.contains("k10temp")
            || l.contains("zenpower")
            || l.contains("cpu")
            || l.contains("package")
            || l.contains("tctl")
            || l.contains("tdie")
        {
            cpu = Some(cpu.map_or(t, |x: f64| x.max(t)));
        } else if l.contains("nvme")
            || l.contains("composite")
            || l.contains("ssd")
            || l.contains("drive")
        {
            disk = Some(disk.map_or(t, |x: f64| x.max(t)));
        } else if l.contains("gpu")
            || l.contains("amdgpu")
            || l.contains("nouveau")
            || l.contains("i915")
            || l.contains("edge")
        {
            gpu = Some(gpu.map_or(t, |x: f64| x.max(t)));
        }
    }
    // На Windows датчики называются иначе (ACPI/thermal zone) — берём максимум как температуру CPU.
    if cpu.is_none() {
        cpu = any;
    }
    (cpu, disk, gpu)
}

#[cfg(target_os = "linux")]
fn read_net_bytes() -> Option<(u64, u64)> {
    let text = fs::read_to_string("/proc/net/dev").ok()?;
    let mut rx = 0u64;
    let mut tx = 0u64;
    for line in text.lines().skip(2) {
        let Some((iface, rest)) = line.split_once(':') else {
            continue;
        };
        let iface = iface.trim();
        if iface == "lo"
            || iface.starts_with("veth")
            || iface.starts_with("docker")
            || iface.starts_with("br-")
        {
            continue;
        }
        let cols: Vec<&str> = rest.split_whitespace().collect();
        if cols.len() >= 9 {
            rx = rx.saturating_add(cols[0].parse().unwrap_or(0));
            tx = tx.saturating_add(cols[8].parse().unwrap_or(0));
        }
    }
    Some((rx, tx))
}

#[cfg(not(target_os = "linux"))]
fn read_net_bytes(nets: &sysinfo::Networks) -> Option<(u64, u64)> {
    let mut rx = 0u64;
    let mut tx = 0u64;
    for (name, data) in nets.list() {
        let n = name.to_ascii_lowercase();
        if n.contains("loopback") || n.contains("isatap") || n.contains("teredo") {
            continue;
        }
        rx = rx.saturating_add(data.total_received());
        tx = tx.saturating_add(data.total_transmitted());
    }
    Some((rx, tx))
}

fn read_battery() -> (Option<u8>, bool) {
    let mut cap: Option<u8> = None;
    let mut on_ac = true;
    if let Ok(rd) = fs::read_dir("/sys/class/power_supply") {
        for e in rd.flatten() {
            let p = e.path();
            let typ = read_trim(&p.join("type")).unwrap_or_default();
            if typ == "Battery" && cap.is_none() {
                cap = read_trim(&p.join("capacity")).and_then(|s| s.parse::<u8>().ok());
            }
            if typ == "Mains" || typ == "AC" {
                if let Some(online) =
                    read_trim(&p.join("online")).and_then(|s| s.parse::<u8>().ok())
                {
                    on_ac = online == 1;
                }
            }
        }
    }
    (cap, on_ac)
}

#[cfg(not(windows))]
pub fn autostart_dir() -> PathBuf {
    let base = std::env::var("XDG_CONFIG_HOME")
        .ok()
        .filter(|s| !s.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| {
            PathBuf::from(std::env::var("HOME").unwrap_or_else(|_| ".".into())).join(".config")
        });
    base.join("autostart")
}

#[cfg(windows)]
pub fn autostart_dir() -> PathBuf {
    let base = std::env::var("APPDATA")
        .ok()
        .filter(|s| !s.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("."));
    base.join("Microsoft")
        .join("Windows")
        .join("Start Menu")
        .join("Programs")
        .join("Startup")
}

#[cfg(not(windows))]
fn load_autostart() -> Vec<AutoItem> {
    let mut out = Vec::new();
    let dir = autostart_dir();
    let Ok(rd) = fs::read_dir(&dir) else {
        return out;
    };
    for e in rd.flatten() {
        let p = e.path();
        if p.extension().and_then(|s| s.to_str()) != Some("desktop") {
            continue;
        }
        let Ok(text) = fs::read_to_string(&p) else {
            continue;
        };
        let mut name = p
            .file_stem()
            .and_then(|s| s.to_str())
            .unwrap_or("Программа")
            .to_string();
        let mut cmd = String::new();
        let mut hidden = false;
        let mut enabled = true;
        for line in text.lines() {
            let l = line.trim();
            if let Some(v) = l.strip_prefix("Name=") {
                if !v.is_empty() {
                    name = v.to_string();
                }
            } else if let Some(v) = l.strip_prefix("Exec=") {
                cmd = v.to_string();
            } else if let Some(v) = l.strip_prefix("Hidden=") {
                hidden = v.trim().eq_ignore_ascii_case("true");
            } else if let Some(v) = l.strip_prefix("X-GNOME-Autostart-enabled=") {
                enabled = !v.trim().eq_ignore_ascii_case("false");
            }
        }
        if cmd.is_empty() {
            continue;
        }
        out.push(AutoItem {
            name,
            cmd,
            enabled: enabled && !hidden,
            path: p,
        });
    }
    out.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
    out
}

/// Windows: папка «Автозагрузка» (Startup). Отключённые элементы получают суффикс .disabled.
#[cfg(windows)]
fn load_autostart() -> Vec<AutoItem> {
    let mut out = Vec::new();
    let dir = autostart_dir();
    let Ok(rd) = fs::read_dir(&dir) else {
        return out;
    };
    for e in rd.flatten() {
        let p = e.path();
        if !p.is_file() {
            continue;
        }
        let fname = p
            .file_name()
            .and_then(|s| s.to_str())
            .unwrap_or("Программа")
            .to_string();
        let low = fname.to_ascii_lowercase();
        let (real_name, enabled) = if let Some(base) = low.strip_suffix(".disabled") {
            (fname[..base.len()].to_string(), false)
        } else {
            (fname.clone(), true)
        };
        let ext = Path::new(&real_name)
            .extension()
            .and_then(|s| s.to_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        if !matches!(ext.as_str(), "lnk" | "exe" | "bat" | "cmd" | "vbs" | "url") {
            continue;
        }
        let name = Path::new(&real_name)
            .file_stem()
            .and_then(|s| s.to_str())
            .unwrap_or("Программа")
            .to_string();
        out.push(AutoItem {
            name,
            cmd: p.to_string_lossy().to_string(),
            enabled,
            path: p,
        });
    }
    out.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
    out
}

#[cfg(not(windows))]
pub fn set_autostart_enabled(item: &AutoItem, on: bool) -> bool {
    let Ok(text) = fs::read_to_string(&item.path) else {
        return false;
    };
    let mut lines: Vec<String> = text
        .lines()
        .filter(|l| {
            let t = l.trim_start();
            !t.starts_with("Hidden=") && !t.starts_with("X-GNOME-Autostart-enabled=")
        })
        .map(|s| s.to_string())
        .collect();
    if on {
        lines.push("X-GNOME-Autostart-enabled=true".into());
    } else {
        lines.push("Hidden=true".into());
    }
    let mut out = lines.join("\n");
    out.push('\n');
    fs::write(&item.path, out).is_ok()
}

#[cfg(windows)]
pub fn set_autostart_enabled(item: &AutoItem, on: bool) -> bool {
    let cur = item.path.to_string_lossy().to_string();
    let low = cur.to_ascii_lowercase();
    let (target, from) = if on {
        if let Some(base) = low.strip_suffix(".disabled") {
            (PathBuf::from(&cur[..base.len()]), item.path.clone())
        } else {
            return true;
        }
    } else if low.ends_with(".disabled") {
        return true;
    } else {
        (PathBuf::from(format!("{cur}.disabled")), item.path.clone())
    };
    fs::rename(&from, &target).is_ok()
}

#[cfg(target_os = "linux")]
fn process_threads(pid: u32) -> u32 {
    if let Ok(text) = fs::read_to_string(format!("/proc/{pid}/status")) {
        for line in text.lines() {
            if let Some(v) = line.strip_prefix("Threads:") {
                return v.trim().parse().unwrap_or(1);
            }
        }
    }
    1
}

#[cfg(not(target_os = "linux"))]
fn process_threads(_pid: u32) -> u32 {
    1
}

pub fn start_worker(
    ctx: eframe::egui::Context,
    shared: Arc<Mutex<Snapshot>>,
    stop: Arc<AtomicBool>,
    wake: Arc<AtomicBool>,
) {
    std::thread::Builder::new()
        .name("sysmon-monitor".into())
        .spawn(move || {
            let mut sys = System::new_all();
            let mut comps = Components::new_with_refreshed_list();
            let mut disks = Disks::new_with_refreshed_list();
            let mut net_prev: Option<(u64, u64, Instant)> = None;
            #[cfg(not(target_os = "linux"))]
            let mut nets = sysinfo::Networks::new_with_refreshed_list();
            let mut tick: u64 = 0;
            let host = System::host_name().unwrap_or_else(|| "Компьютер".into());
            let os = System::name()
                .filter(|s| !s.trim().is_empty())
                .or_else(|| System::long_os_version().filter(|s| !s.trim().is_empty()))
                .unwrap_or_else(|| {
                    if cfg!(windows) {
                        "Windows".into()
                    } else {
                        "Linux".into()
                    }
                });
            std::thread::sleep(sysinfo::MINIMUM_CPU_UPDATE_INTERVAL);
            while !stop.load(Ordering::Relaxed) {
                let round_start = Instant::now();
                sys.refresh_cpu_usage();
                sys.refresh_memory();
                sys.refresh_processes_specifics(
                    ProcessesToUpdate::All,
                    true,
                    sysinfo::ProcessRefreshKind::nothing()
                        .with_memory()
                        .with_cpu(),
                );
                comps.refresh(true);
                if tick % 5 == 0 {
                    disks.refresh(true);
                }
                let mut m = Metrics::default();
                m.cpu = sys.global_cpu_usage() as f64;
                let total_mem = sys.total_memory() as f64;
                let avail_mem = sys.available_memory() as f64;
                let used_mem = (total_mem - avail_mem).max(0.0);
                m.total_gb = total_mem / 1_073_741_824.0;
                m.ram = if total_mem > 0.0 {
                    used_mem / total_mem * 100.0
                } else {
                    0.0
                };
                let total_pg = (sys.total_memory() + sys.total_swap()) as f64;
                let used_pg = (used_mem + sys.used_swap() as f64).max(0.0);
                m.swap = if total_pg > 0.0 {
                    (used_pg / total_pg * 100.0).clamp(0.0, 100.0)
                } else {
                    0.0
                };
                // диск: системный (Windows — %SystemDrive%\, Linux — "/") или первый подходящий
                let mut chosen = None;
                #[cfg(windows)]
                {
                    let sysdrive = std::env::var("SystemDrive").unwrap_or_else(|_| "C:".into());
                    for d in disks.list() {
                        let mp = d.mount_point().to_string_lossy().to_ascii_lowercase();
                        if d.total_space() > 0 && mp.starts_with(&sysdrive.to_ascii_lowercase()) {
                            chosen = Some(d);
                            break;
                        }
                    }
                }
                #[cfg(not(windows))]
                for d in disks.list() {
                    if d.mount_point() == Path::new("/") && d.total_space() > 0 {
                        chosen = Some(d);
                        break;
                    }
                }
                if chosen.is_none() {
                    chosen = disks
                        .list()
                        .iter()
                        .find(|d| d.total_space() > 0 && !d.is_removable());
                }
                if let Some(d) = chosen {
                    let total = d.total_space() as f64;
                    let avail = d.available_space() as f64;
                    m.disk_total_gb = total / 1_073_741_824.0;
                    m.free_disk_gb = avail / 1_073_741_824.0;
                    m.disk = if total > 0.0 {
                        ((total - avail) / total * 100.0).clamp(0.0, 100.0)
                    } else {
                        0.0
                    };
                    m.disk_name = d.mount_point().to_string_lossy().to_string();
                } else {
                    m.disk_name = if cfg!(windows) {
                        "C:\\".into()
                    } else {
                        "/".into()
                    };
                }
                let (mut tc, mut td, mut tg) = components_temps(&comps);
                let (sc, sd, sg) = read_sysfs_temps();
                tc = tc.or(sc);
                td = td.or(sd);
                tg = tg.or(sg);
                m.temp_cpu = tc;
                m.temp_disk = td;
                m.temp_gpu = tg;
                if let Some(c) = sys.cpus().first() {
                    m.cpu_freq_mhz = c.frequency();
                }
                m.cores = sys.cpus().len();
                m.core_load = sys.cpus().iter().map(|c| c.cpu_usage() as f64).collect();
                m.uptime_h = System::uptime() as f64 / 3600.0;
                m.host = host.clone();
                m.os = os.clone();
                m.cpu_model = sys
                    .cpus()
                    .first()
                    .map(|c| c.brand().trim().to_string())
                    .unwrap_or_default();
                let la = System::load_average();
                m.load_avg = (la.one, la.five, la.fifteen);
                let (bat, ac) = read_battery();
                m.battery = bat;
                m.on_ac = ac;
                #[cfg(not(target_os = "linux"))]
                nets.refresh(true);
                #[cfg(target_os = "linux")]
                let net_bytes = read_net_bytes();
                #[cfg(not(target_os = "linux"))]
                let net_bytes = read_net_bytes(&nets);
                if let Some((rx, tx)) = net_bytes {
                    let now = Instant::now();
                    if let Some((prx, ptx, pt)) = net_prev {
                        let dt = now.duration_since(pt).as_secs_f64();
                        if dt > 0.05 && dt < 8.0 {
                            m.net_down = rx.saturating_sub(prx) as f64 / dt;
                            m.net_up = tx.saturating_sub(ptx) as f64 / dt;
                        }
                    }
                    net_prev = Some((rx, tx, now));
                }
                // процессы
                let mut procs: Vec<ProcInfo> = Vec::with_capacity(sys.processes().len());
                for (pid, p) in sys.processes() {
                    let pid_u = pid.as_u32();
                    procs.push(ProcInfo {
                        pid: pid_u,
                        name: p.name().to_string_lossy().to_string(),
                        cpu: p.cpu_usage().min(100.0),
                        mem: p.memory(),
                        threads: process_threads(pid_u),
                    });
                }
                procs.sort_by(|a, b| b.mem.cmp(&a.mem));
                let mut top_cpu: Vec<ProcInfo> = procs
                    .iter()
                    .filter(|p| p.cpu >= 0.05 && p.pid != 0)
                    .cloned()
                    .collect();
                top_cpu.sort_by(|a, b| {
                    b.cpu
                        .partial_cmp(&a.cpu)
                        .unwrap_or(std::cmp::Ordering::Equal)
                });
                top_cpu.truncate(5);
                let autostart = load_autostart();
                tick += 1;
                {
                    let mut g = shared.lock().unwrap();
                    *g = Snapshot {
                        version: tick,
                        metrics: m.clone(),
                        procs,
                        top_cpu,
                        autostart,
                    };
                }
                ctx.request_repaint();
                // журнал оценки раз в минуту
                if tick % 60 == 0 {
                    let d = diagnose(&m);
                    let hdir = crate::settings::config_dir();
                    let _ = fs::create_dir_all(&hdir);
                    let hpath = hdir.join("history.csv");
                    let is_new = !hpath.exists()
                        || fs::metadata(&hpath)
                            .map(|md| md.len() > 512 * 1024)
                            .unwrap_or(false);
                    if fs::metadata(&hpath)
                        .map(|md| md.len() > 512 * 1024)
                        .unwrap_or(false)
                    {
                        let _ = fs::remove_file(&hpath);
                    }
                    let mut line = String::new();
                    if is_new {
                        line.push_str(
                            "\u{FEFF}Дата и время;Оценка;ЦП %;ОЗУ %;Диск %;Темп. CPU\r\n",
                        );
                    }
                    let now = chrono::Local::now();
                    line.push_str(&format!(
                        "{};{};{:.0};{:.0};{:.0};{}\r\n",
                        now.format("%Y-%m-%d %H:%M"),
                        d.score,
                        m.cpu,
                        m.ram,
                        m.disk,
                        m.temp_cpu
                            .map(|t| format!("{t:.0}"))
                            .unwrap_or_else(|| "-".into())
                    ));
                    if let Ok(mut f) = fs::OpenOptions::new()
                        .create(true)
                        .append(true)
                        .open(&hpath)
                    {
                        use std::io::Write;
                        let _ = f.write_all(line.as_bytes());
                    }
                }
                let elapsed = round_start.elapsed();
                let interval = Duration::from_millis(1000);
                if elapsed < interval {
                    // спим короткими кусками, чтобы быстро завершиться по stop
                    let mut left = interval - elapsed;
                    while left > Duration::ZERO && !stop.load(Ordering::Relaxed) {
                        if wake.swap(false, Ordering::Relaxed) {
                            break;
                        }
                        let step = left.min(Duration::from_millis(50));
                        std::thread::sleep(step);
                        left = left.saturating_sub(step);
                    }
                }
            }
        })
        .expect("не удалось запустить поток мониторинга");
}

/// Каталог для отчётов: Documents/SysMon (учитывает XDG_DOCUMENTS_DIR и ~/Документы).
pub fn reports_dir() -> PathBuf {
    if let Ok(p) = std::env::var("SYSMON_REPORT_DIR") {
        if !p.is_empty() {
            return PathBuf::from(p);
        }
    }
    #[cfg(windows)]
    {
        // Windows: %USERPROFILE%\Documents\SysMon (как в C++-версии 2.0).
        let prof = PathBuf::from(std::env::var("USERPROFILE").unwrap_or_else(|_| ".".into()));
        let docs = prof.join("Documents");
        let docs = if docs.exists() { docs } else { prof };
        return docs.join("SysMon");
    }
    #[allow(unreachable_code)]
    let home = PathBuf::from(std::env::var("HOME").unwrap_or_else(|_| ".".into()));
    let mut docs: Option<PathBuf> = None;
    if let Ok(cfg) = fs::read_to_string(home.join(".config/user-dirs.dirs")) {
        for line in cfg.lines() {
            if let Some(rest) = line.strip_prefix("XDG_DOCUMENTS_DIR=") {
                let v = rest
                    .trim()
                    .trim_matches('"')
                    .replace("$HOME", &home.to_string_lossy());
                if !v.is_empty() {
                    docs = Some(PathBuf::from(v));
                }
            }
        }
    }
    let docs = docs.unwrap_or_else(|| {
        let ru = home.join("Документы");
        if ru.exists() {
            ru
        } else {
            home.join("Documents")
        }
    });
    docs.join("SysMon")
}

/// Очистка временных файлов: возвращает (количество, байты).
/// Если delete=false — только считает; ссылки и чужие каталоги не трогаем.
pub fn clean_temp_dir(root: &Path, cutoff: SystemTime, delete: bool) -> (usize, u64) {
    let mut count = 0usize;
    let mut bytes = 0u64;
    let Ok(rd) = fs::read_dir(root) else {
        return (0, 0);
    };
    for e in rd.flatten() {
        let Ok(ft) = e.file_type() else {
            continue;
        };
        if ft.is_symlink() {
            continue;
        }
        let p = e.path();
        if ft.is_dir() {
            let (c, b) = clean_temp_dir(&p, cutoff, delete);
            count += c;
            bytes += b;
        } else if ft.is_file() {
            let Ok(md) = e.metadata() else {
                continue;
            };
            let Ok(modif) = md.modified() else {
                continue;
            };
            if modif < cutoff {
                if !delete || fs::remove_file(&p).is_ok() {
                    count += 1;
                    bytes += md.len();
                }
            }
        }
    }
    (count, bytes)
}

pub fn temp_cutoff() -> SystemTime {
    SystemTime::now() - Duration::from_secs(7 * 24 * 3600)
}

/// Завершение процесса с защитой PID 0, 1, 4 и самой программы.
pub fn kill_process(pid: u32, name: &str) -> Result<String, String> {
    let own = std::process::id();
    if pid == 0 || pid == 1 || pid == 4 || pid == own {
        return Err("Этот процесс завершать нельзя (системный или сама программа)".into());
    }
    let out = if cfg!(target_os = "windows") {
        std::process::Command::new("taskkill")
            .args(["/PID", &pid.to_string(), "/F"])
            .output()
    } else {
        std::process::Command::new("kill")
            .args(["-TERM", &pid.to_string()])
            .output()
    };
    match out {
        Ok(o) if o.status.success() => Ok(format!("Процесс «{name}» завершён")),
        Ok(_) => Err("Недостаточно прав или процесс уже завершён".into()),
        Err(_) => Err("Не удалось завершить процесс".into()),
    }
}

/// Прочитать последние известные процессы из среза (для формы подтверждения).
pub fn find_proc(snap: &Snapshot, pid: u32) -> Option<ProcInfo> {
    snap.procs.iter().find(|p| p.pid == pid).cloned()
}

/// Форматирование скорости сети.
pub fn rate_text(b: f64) -> String {
    if b < 1024.0 {
        format!("{b:.0} Б/с")
    } else if b < 1_048_576.0 {
        format!("{:.0} КБ/с", b / 1024.0)
    } else {
        format!("{:.1} МБ/с", b / 1_048_576.0)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn diagnosis_matches_original_rules() {
        let mut m = Metrics::default();
        m.cpu = 10.0;
        m.ram = 50.0;
        m.swap = 10.0;
        m.disk = 20.0;
        m.uptime_h = 2.0;
        assert_eq!(diagnose(&m).score, 100);
        m.cpu = 95.0;
        m.ram = 80.0;
        m.disk = 85.0;
        let d = diagnose(&m);
        assert_eq!(d.score, 55);
        assert_eq!(d.levels, [2, 1, 0, 1]);
        m.ram = 95.0;
        m.swap = 75.0;
        m.disk = 95.0;
        m.uptime_h = 24.0 * 15.0;
        assert_eq!(diagnose(&m).score, 0);
    }

    #[test]
    fn temp_cleanup_scan_and_delete() {
        let dir = std::env::temp_dir().join(format!("sysmon_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(dir.join("sub")).unwrap();
        fs::write(dir.join("old.tmp"), b"12345").unwrap();
        fs::write(dir.join("sub").join("nested.tmp"), b"abc").unwrap();
        let future = SystemTime::now() + Duration::from_secs(60);
        let (cnt, bytes) = clean_temp_dir(&dir, future, false);
        assert_eq!(cnt, 2);
        assert_eq!(bytes, 8);
        assert!(dir.join("old.tmp").exists());
        let (cnt2, _) = clean_temp_dir(&dir, future, true);
        assert_eq!(cnt2, 2);
        assert!(!dir.join("old.tmp").exists());
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn protect_system_and_own_pid() {
        let own = std::process::id();
        assert!(kill_process(0, "x").is_err());
        assert!(kill_process(4, "System").is_err());
        assert!(kill_process(own, "sysmon").is_err());
    }
}
