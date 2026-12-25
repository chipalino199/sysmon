//! Настройки SysMon: [ui] и [overlay] в settings.ini (совместимы с C++-версией по ключам).
use std::fs;
use std::path::PathBuf;

pub const OVERLAY_KEYS: [&str; 12] = [
    "fps",
    "low",
    "frametime",
    "cpu",
    "cputemp",
    "cpuclock",
    "cpupower",
    "gpu",
    "temp",
    "ram",
    "ssdtemp",
    "fan",
];
pub const OVERLAY_NAMES: [&str; 12] = [
    "FPS",
    "FPS 1% low",
    "Кадр, мс",
    "Процессор",
    "Темп. CPU",
    "Частота CPU",
    "Мощн. CPU",
    "Видеокарта",
    "Темп. GPU",
    "ОЗУ",
    "Темп. диска",
    "Кулеры",
];
pub const OVERLAY_UNITS: [&str; 12] = [
    "", "", " мс", "%", " °C", " МГц", " Вт", "%", " °C", "%", " °C", " об/м",
];
pub const ZOOMS: [i32; 8] = [0, 80, 90, 100, 115, 130, 150, 175];

#[derive(Clone)]
pub struct OverlaySettings {
    pub enabled: bool,
    pub show: [bool; 12],
    pub graphs: bool,
    pub corner: u8,
    pub size: u8,
    pub opacity: u8,
    pub period: u16,
    pub compact: bool,
    pub labels: bool,
}

impl Default for OverlaySettings {
    fn default() -> Self {
        Self {
            enabled: false,
            // по умолчанию: FPS, 1% low, процессор, температура и частота CPU, ОЗУ
            show: [
                true, true, false, true, true, true, false, false, false, true, false, false,
            ],
            graphs: true,
            corner: 1,
            size: 1,
            opacity: 85,
            period: 1000,
            compact: false,
            labels: true,
        }
    }
}

#[derive(Clone)]
pub struct Settings {
    pub dark: bool,
    pub zoom: i32,
    pub overlay: OverlaySettings,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            dark: false,
            zoom: 0,
            overlay: OverlaySettings::default(),
        }
    }
}

pub fn config_dir() -> PathBuf {
    if let Ok(p) = std::env::var("SYSMON_CONFIG_DIR") {
        if !p.is_empty() {
            return PathBuf::from(p);
        }
    }
    // Windows: %APPDATA%\SysMon (как в C++-версии 2.0), Linux: ~/.config/sysmon.
    #[cfg(windows)]
    {
        let base = std::env::var("APPDATA")
            .ok()
            .filter(|s| !s.is_empty())
            .map(PathBuf::from)
            .unwrap_or_else(|| {
                PathBuf::from(std::env::var("USERPROFILE").unwrap_or_else(|_| ".".into()))
                    .join("AppData")
                    .join("Roaming")
            });
        base.join("SysMon")
    }
    #[cfg(not(windows))]
    {
        let base = std::env::var("XDG_CONFIG_HOME")
            .ok()
            .filter(|s| !s.is_empty())
            .map(PathBuf::from)
            .unwrap_or_else(|| {
                PathBuf::from(std::env::var("HOME").unwrap_or_else(|_| ".".into())).join(".config")
            });
        base.join("sysmon")
    }
}

pub fn settings_path() -> PathBuf {
    config_dir().join("settings.ini")
}

fn parse_bool(v: &str, def: bool) -> bool {
    match v.trim().trim_matches('"').to_ascii_lowercase().as_str() {
        "1" | "true" | "yes" | "on" => true,
        "0" | "false" | "no" | "off" => false,
        _ => def,
    }
}

impl Settings {
    pub fn load() -> Self {
        let mut s = Settings::default();
        let Ok(text) = fs::read_to_string(settings_path()) else {
            return s;
        };
        let mut section = String::new();
        for raw in text.lines() {
            let line = raw.trim();
            if line.is_empty() || line.starts_with(';') || line.starts_with('#') {
                continue;
            }
            if line.starts_with('[') && line.ends_with(']') {
                section = line[1..line.len() - 1].trim().to_ascii_lowercase();
                continue;
            }
            let Some((k, v)) = line.split_once('=') else {
                continue;
            };
            let k = k.trim().to_ascii_lowercase();
            let v = v.trim();
            match section.as_str() {
                "ui" => match k.as_str() {
                    "dark" => s.dark = parse_bool(v, s.dark),
                    "zoom" => {
                        if let Ok(z) = v.parse::<i32>() {
                            if ZOOMS.contains(&z) {
                                s.zoom = z;
                            }
                        }
                    }
                    _ => {}
                },
                "overlay" => match k.as_str() {
                    "enabled" => s.overlay.enabled = parse_bool(v, s.overlay.enabled),
                    "graphs" => s.overlay.graphs = parse_bool(v, s.overlay.graphs),
                    "compact" => s.overlay.compact = parse_bool(v, s.overlay.compact),
                    "labels" => s.overlay.labels = parse_bool(v, s.overlay.labels),
                    "corner" => {
                        if let Ok(c) = v.parse::<u8>() {
                            s.overlay.corner = c & 3;
                        }
                    }
                    "size" => {
                        if let Ok(z) = v.parse::<u8>() {
                            s.overlay.size = z.min(2);
                        }
                    }
                    "opacity" => {
                        if let Ok(o) = v.parse::<u8>() {
                            s.overlay.opacity = o.clamp(40, 100);
                        }
                    }
                    "period" => {
                        if let Ok(p) = v.parse::<i32>() {
                            s.overlay.period = p.clamp(500, 2000) as u16;
                        }
                    }
                    other => {
                        if let Some(i) = OVERLAY_KEYS.iter().position(|k| *k == other) {
                            s.overlay.show[i] = parse_bool(v, s.overlay.show[i]);
                        }
                    }
                },
                _ => {}
            }
        }
        s
    }

    pub fn save(&self) -> Result<(), String> {
        let dir = config_dir();
        fs::create_dir_all(&dir).map_err(|e| format!("Не удалось создать папку настроек: {e}"))?;
        let mut out = String::new();
        out.push_str("[ui]\n");
        out.push_str(&format!("dark={}\n", if self.dark { 1 } else { 0 }));
        out.push_str(&format!("zoom={}\n", self.zoom));
        out.push_str("\n[overlay]\n");
        out.push_str(&format!(
            "enabled={}\n",
            if self.overlay.enabled { 1 } else { 0 }
        ));
        for (i, key) in OVERLAY_KEYS.iter().enumerate() {
            out.push_str(&format!(
                "{}={}\n",
                key,
                if self.overlay.show[i] { 1 } else { 0 }
            ));
        }
        out.push_str(&format!(
            "graphs={}\n",
            if self.overlay.graphs { 1 } else { 0 }
        ));
        out.push_str(&format!("corner={}\n", self.overlay.corner));
        out.push_str(&format!("size={}\n", self.overlay.size));
        out.push_str(&format!("opacity={}\n", self.overlay.opacity));
        out.push_str(&format!("period={}\n", self.overlay.period));
        out.push_str(&format!(
            "compact={}\n",
            if self.overlay.compact { 1 } else { 0 }
        ));
        out.push_str(&format!(
            "labels={}\n",
            if self.overlay.labels { 1 } else { 0 }
        ));
        fs::write(settings_path(), out).map_err(|e| format!("Не удалось сохранить настройки: {e}"))
    }
}
