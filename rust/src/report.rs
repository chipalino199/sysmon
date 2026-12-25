//! Генерация отчётов: HTML в новом чёрно-белом пиксельном стиле и CSV для Excel.
use std::fs;
use std::path::{Path, PathBuf};

use crate::monitor::{reports_dir, Diagnosis, Metrics, Snapshot};
use crate::theme::mascot_svg;

const PRESS_START: &[u8] = include_bytes!("../assets/PressStart2P.ttf");
const HANDJET: &[u8] = include_bytes!("../assets/Handjet.ttf");

fn b64(data: &[u8]) -> String {
    const T: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity((data.len() + 2) / 3 * 4);
    let mut i = 0;
    while i + 3 <= data.len() {
        let n = ((data[i] as u32) << 16) | ((data[i + 1] as u32) << 8) | data[i + 2] as u32;
        out.push(T[((n >> 18) & 63) as usize] as char);
        out.push(T[((n >> 12) & 63) as usize] as char);
        out.push(T[((n >> 6) & 63) as usize] as char);
        out.push(T[(n & 63) as usize] as char);
        i += 3;
    }
    let rem = data.len() - i;
    if rem == 1 {
        let n = (data[i] as u32) << 16;
        out.push(T[((n >> 18) & 63) as usize] as char);
        out.push(T[((n >> 12) & 63) as usize] as char);
        out.push('=');
        out.push('=');
    } else if rem == 2 {
        let n = ((data[i] as u32) << 16) | ((data[i + 1] as u32) << 8);
        out.push(T[((n >> 18) & 63) as usize] as char);
        out.push(T[((n >> 12) & 63) as usize] as char);
        out.push(T[((n >> 6) & 63) as usize] as char);
        out.push('=');
    }
    out
}

fn esc(s: &str) -> String {
    let mut r = String::with_capacity(s.len() + 8);
    for c in s.chars() {
        match c {
            '&' => r.push_str("&amp;"),
            '<' => r.push_str("&lt;"),
            '>' => r.push_str("&gt;"),
            '"' => r.push_str("&quot;"),
            '\'' => r.push_str("&#39;"),
            _ => r.push(c),
        }
    }
    r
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

fn svg_points(hist: &[f64], w: f32, h: f32, pad: f32) -> (Vec<(f32, f32)>, String) {
    // в отчёте график занимает всю ширину карточки (последние до 90 значений)
    let n = hist.len();
    let mut pts = Vec::with_capacity(n);
    let mut s = String::new();
    for (i, v) in hist.iter().enumerate() {
        let x = if n > 1 {
            pad + (w - 2.0 * pad) * i as f32 / (n - 1) as f32
        } else {
            pad
        };
        let y = h - pad - ((*v as f32).clamp(0.0, 100.0) / 100.0) * (h - 2.0 * pad);
        pts.push((x, y));
        s.push_str(&format!("{:.1},{:.1} ", x, y));
    }
    (pts, s.trim_end().to_string())
}

fn area_points(hist: &[f64], w: f32, h: f32, pad: f32) -> String {
    let (pts, line) = svg_points(hist, w, h, pad);
    if pts.is_empty() {
        return String::new();
    }
    let first_x = pts[0].0;
    let last_x = pts[pts.len() - 1].0;
    format!(
        "{line} {last_x:.1},{:.1} {first_x:.1},{:.1}",
        h - pad,
        h - pad
    )
}

fn bar_blocks(score: i32) -> String {
    let on = ((score.clamp(0, 100) as f32 / 100.0) * 24.0).round() as usize;
    let mut s = String::from("<div class=\"blocks\" aria-hidden=\"true\">");
    for i in 0..24 {
        s.push_str(&format!(
            "<i class=\"{}\"></i>",
            if i < on { "on" } else { "" }
        ));
    }
    s.push_str("</div>");
    s
}

fn metric_row(
    name: &str,
    value: &str,
    pct: Option<f64>,
    th: Option<[f64; 2]>,
    sub: &str,
) -> String {
    let mut bars = String::new();
    if let Some(v) = pct {
        let fw = v.clamp(0.0, 100.0);
        bars.push_str("<div class=\"bar\">");
        bars.push_str(&format!(
            "<span class=\"fill\" style=\"width:{fw:.1}%\"></span>"
        ));
        if let Some(t) = th {
            bars.push_str(&format!(
                "<span class=\"tick\" style=\"left:{:.1}%\"></span>",
                t[0]
            ));
            bars.push_str(&format!(
                "<span class=\"tick\" style=\"left:{:.1}%\"></span>",
                t[1]
            ));
        }
        bars.push_str("</div>");
    }
    format!(
        "<div class=\"metric\"><div class=\"metric-head\"><span class=\"metric-name\">{}</span><span class=\"metric-val\">{}</span></div>{}<div class=\"metric-sub\">{}</div></div>",
        esc(name),
        esc(value),
        bars,
        esc(sub)
    )
}

/// Собирает HTML-отчёт в новом дизайне (чёрно-белый пиксельный стиль).
pub fn build_html(
    snap: &Snapshot,
    diag: &Diagnosis,
    hist_cpu: &[f64],
    hist_ram: &[f64],
    _hist_swap: &[f64],
    _hist_disk: &[f64],
    now: chrono::DateTime<chrono::Local>,
) -> String {
    let m: &Metrics = &snap.metrics;
    let temp_txt = m
        .temp_cpu
        .map(|t| format!("{t:.0} °C"))
        .unwrap_or_else(|| "нет данных".into());
    let temp_sub = match (&m.temp_cpu, &m.temp_disk, &m.temp_gpu) {
        (Some(c), d, g) => {
            let mut parts = vec![format!("CPU {c:.0} °C")];
            if let Some(v) = d {
                parts.push(format!("диск {v:.0} °C"));
            }
            if let Some(v) = g {
                parts.push(format!("GPU {v:.0} °C"));
            }
            parts.join(" · ")
        }
        _ => "датчик не найден (на Windows — через LibreHardwareMonitor)".into(),
    };
    let score = diag.score;
    let level_cls = match diag.level() {
        0 => "ok",
        1 => "warn",
        _ => "bad",
    };
    let issues = diag.advices.iter().filter(|a| a.level > 0).count();
    let (_, cpu_line) = svg_points(hist_cpu, 720.0, 210.0, 16.0);
    let (_, ram_line) = svg_points(hist_ram, 720.0, 210.0, 16.0);
    let cpu_area = area_points(hist_cpu, 720.0, 210.0, 16.0);
    let date_str = now.format("%d.%m.%Y, %H:%M").to_string();
    let mut adv_html = String::new();
    if diag.advices.is_empty() {
        adv_html.push_str("<div class=\"empty-advice\"><span class=\"mark\">OK</span><div><b>Проблем не обнаружено</b><br>Все показатели ниже порогов «внимание».</div></div>");
    } else {
        for (i, a) in diag.advices.iter().enumerate() {
            let tag = match a.level {
                2 => "КРИТИЧНО",
                1 => "ВНИМАНИЕ",
                _ => "СОВЕТ",
            };
            let cls = match a.level {
                2 => "crit",
                1 => "warn",
                _ => "tip",
            };
            adv_html.push_str(&format!(
                "<article class=\"advice {cls}\"><div class=\"num\">{:02}</div><div class=\"adv-body\"><div class=\"adv-top\"><span class=\"tag\">{tag}</span><h3>{}</h3></div><p>{}</p></div></article>",
                i + 1,
                esc(&a.title),
                esc(&a.text)
            ));
        }
    }
    let disk_sub = if m.disk_total_gb > 0.0 {
        format!(
            "Занято {:.0} из {:.0} ГБ · свободно {:.1} ГБ",
            (m.disk_total_gb - m.free_disk_gb).max(0.0),
            m.disk_total_gb,
            m.free_disk_gb
        )
    } else {
        String::new()
    };
    let metrics_html = [
        metric_row(
            "Процессор",
            &format!("{:.0}%", m.cpu),
            Some(m.cpu),
            Some([70.0, 90.0]),
            &format!(
                "{} логических ядер · {:.2} GHz",
                m.cores,
                m.cpu_freq_mhz as f64 / 1000.0
            ),
        ),
        metric_row(
            "Оперативная память",
            &format!("{:.0}%", m.ram),
            Some(m.ram),
            Some([75.0, 90.0]),
            &format!("Всего {:.1} ГБ", m.total_gb),
        ),
        metric_row(
            "Виртуальная память",
            &format!("{:.0}%", m.swap),
            Some(m.swap),
            Some([40.0, 70.0]),
            "Выделено от лимита системы",
        ),
        metric_row(
            &format!("Диск {}", m.disk_name),
            &format!("{:.0}%", m.disk),
            Some(m.disk),
            Some([80.0, 92.0]),
            &disk_sub,
        ),
        metric_row("Температура CPU", &temp_txt, None, None, &temp_sub),
    ]
    .concat();
    let press_b64 = b64(PRESS_START);
    let hand_b64 = b64(HANDJET);
    let mascot = mascot_svg("currentColor")
        .replace("width=\"96\" height=\"96\"", "width=\"56\" height=\"56\"");
    format!(
        r##"<!doctype html>
<html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Отчёт SysMon</title>
<style>
@font-face{{font-family:"PressStart";src:url(data:font/ttf;base64,{press_b64}) format("truetype");font-display:swap}}
@font-face{{font-family:"Handjet";src:url(data:font/ttf;base64,{hand_b64}) format("truetype");font-display:swap}}
:root{{--bg:#f2f2f2;--card:#ffffff;--ink:#0a0a0a;--dim:#4a4a4a;--soft:#e4e4e4;--line:#0a0a0a}}
@media(prefers-color-scheme:dark){{:root{{--bg:#0a0a0a;--card:#0a0a0a;--ink:#ffffff;--dim:#b8b8b8;--soft:#262626;--line:#ffffff}}}}
*{{box-sizing:border-box}}
html,body{{margin:0;padding:0;background:var(--bg);color:var(--ink)}}
body{{font-family:"Handjet","DejaVu Sans",Arial,sans-serif;font-size:21px;line-height:1.25}}
b,strong{{font-weight:700}}
.page{{max-width:920px;margin:0 auto;padding:28px 18px 40px}}
.pix{{font-family:"PressStart",monospace;line-height:1.35}}
.top{{display:flex;align-items:flex-start;justify-content:space-between;gap:16px;border-bottom:3px solid var(--line);padding-bottom:14px;margin-bottom:22px}}
.brand{{display:flex;gap:14px;align-items:center}}
.logo{{width:64px;height:64px;display:flex;align-items:center;justify-content:center;background:var(--ink);color:var(--card);padding:6px}}
.logo svg{{width:52px;height:52px}}
h1{{font-family:"PressStart",monospace;font-size:21px;margin:0 0 8px}}
.sub{{color:var(--dim);font-size:18px}}
.date{{font-family:"PressStart",monospace;font-size:10px;text-align:right;color:var(--dim);white-space:nowrap}}
.grid2{{display:grid;grid-template-columns:280px 1fr;gap:18px;margin-bottom:18px}}
.box{{background:var(--card);border:2px solid var(--line);box-shadow:5px 5px 0 var(--line);padding:16px 18px;margin-bottom:18px}}
.score-box{{margin:0;display:flex;flex-direction:column;justify-content:space-between;min-height:230px}}
.label{{font-family:"PressStart",monospace;font-size:9px;color:var(--dim);letter-spacing:.02em}}
.score{{font-family:"PressStart",monospace;font-size:62px;line-height:1;margin:10px 0 4px}}
.score small{{font-family:"Handjet",sans-serif;font-size:20px;color:var(--dim);margin-left:4px}}
.blocks{{display:grid;grid-template-columns:repeat(12,1fr);gap:4px;margin-top:12px}}
.blocks i{{display:block;height:12px;border:1px solid var(--line)}}
.blocks i.on{{background:var(--ink)}}
.status{{display:inline-block;font-family:"PressStart",monospace;font-size:12px;padding:10px 12px;border:2px solid var(--line);margin-bottom:12px}}
.status.bad{{background:var(--ink);color:var(--card)}}
.summary p{{margin:8px 0 0;color:var(--dim)}}
.kv{{display:flex;justify-content:space-between;gap:14px;padding:5px 0;border-bottom:1px dashed var(--soft)}}
.kv:last-child{{border-bottom:0}}
.kv span:first-child{{color:var(--dim)}}
.kv b{{text-align:right}}
h2{{font-family:"PressStart",monospace;font-size:13px;margin:0 0 12px;display:flex;align-items:center;gap:10px}}
h2:before{{content:"";display:inline-block;width:12px;height:12px;background:var(--ink)}}
.metrics{{display:grid;grid-template-columns:1fr 1fr;gap:14px 22px}}
.metric-head{{display:flex;justify-content:space-between;align-items:baseline;gap:10px;margin-bottom:4px}}
.metric-val{{font-family:"PressStart",monospace;font-size:11px}}
.bar{{position:relative;height:14px;border:2px solid var(--line);background:var(--soft);overflow:hidden}}
.fill{{display:block;height:100%;background:var(--ink)}}
.tick{{position:absolute;top:-2px;bottom:-2px;width:2px;background:var(--dim);opacity:.7}}
.metric-sub{{color:var(--dim);font-size:17px;margin-top:3px}}
.advice{{display:flex;gap:14px;border:2px solid var(--line);padding:12px 14px;margin:0 0 12px;background:var(--card)}}
.advice .num{{font-family:"PressStart",monospace;font-size:15px;min-width:40px}}
.advice.crit .num{{background:var(--ink);color:var(--card);text-align:center;padding:6px 0;height:fit-content}}
.adv-top{{display:flex;align-items:center;gap:10px;flex-wrap:wrap}}
.advice h3{{font-family:"PressStart",monospace;font-size:10px;margin:0;line-height:1.5}}
.advice p{{margin:6px 0 0;color:var(--dim)}}
.tag{{font-family:"PressStart",monospace;font-size:8px;border:1px solid var(--line);padding:4px 6px}}
.advice.crit .tag{{background:var(--ink);color:var(--card)}}
.empty-advice{{display:flex;gap:14px;align-items:center;font-size:22px}}
.empty-advice .mark{{font-family:"PressStart",monospace;font-size:12px;border:2px solid var(--line);padding:10px 8px}}
.chart svg{{display:block;width:100%;height:auto}}
.legend{{display:flex;gap:18px;flex-wrap:wrap;color:var(--dim);font-size:17px;margin:2px 0 8px}}
.legend i{{display:inline-block;width:18px;height:4px;background:var(--ink);vertical-align:middle;margin-right:6px}}
.legend i.dash{{background:repeating-linear-gradient(90deg,var(--dim) 0 4px,transparent 4px 7px)}}
.foot{{display:flex;justify-content:space-between;gap:12px;flex-wrap:wrap;border-top:3px solid var(--line);padding-top:12px;color:var(--dim);font-size:17px;margin-top:6px}}
@media(max-width:700px){{.grid2{{grid-template-columns:1fr}}.metrics{{grid-template-columns:1fr}}.date{{white-space:normal}}}}
@media print{{body{{background:#fff;color:#0a0a0a}} .box{{box-shadow:none}}}}
</style></head><body><div class="page">
<div class="top"><div class="brand"><div class="logo">{mascot}</div><div><h1>ОТЧЁТ SYSMON</h1><div class="sub">Состояние компьютера, оценка и советы</div></div></div><div class="date">SysMon 3.0<br>{date_str}</div></div>
<div class="grid2">
<div class="box score-box"><div><div class="label">ОЦЕНКА СОСТОЯНИЯ</div><div class="score">{score}<small>/ 100</small></div>{blocks}</div><div class="label">ПОРОГИ: ВНИМАНИЕ / КРИТИЧНО</div></div>
<div class="box summary"><div class="status {level_cls}">{status_long}</div><div class="kv"><span>Замечаний</span><b>{issues}</b></div><div class="kv"><span>Время работы</span><b>{uptime}</b></div><div class="kv"><span>Компьютер</span><b>{host}</b></div><p>Оценка считается по правилам: старт 100, «внимание» −10, «критично» −25, более 14 суток без перезагрузки −5. Программа не использует сеть и не отправляет данные.</p></div>
</div>
<div class="box"><h2>ПОКАЗАТЕЛИ</h2><div class="metrics">{metrics_html}</div></div>
<div class="box"><h2>РЕКОМЕНДАЦИИ</h2>{adv_html}</div>
<div class="box chart"><h2>ИСТОРИЯ НАГРУЗКИ · 90 СЕКУНД</h2>
<div class="legend"><span><i></i>Процессор</span><span><i class="dash"></i>Память</span></div>
<svg viewBox="0 0 720 210" role="img" aria-label="График нагрузки">
<g stroke="currentColor" stroke-opacity=".22" stroke-width="1"><line x1="16" y1="16" x2="704" y2="16"/><line x1="16" y1="105" x2="704" y2="105"/><line x1="16" y1="194" x2="704" y2="194"/></g>
<g fill="currentColor" font-size="11" font-family="monospace"><text x="18" y="28">100</text><text x="18" y="117">50</text><text x="18" y="192">0</text></g>
<polygon points="{cpu_area}" fill="currentColor" fill-opacity=".08"/>
<polyline fill="none" stroke="currentColor" stroke-width="2.6" stroke-linejoin="round" points="{ram_line}" stroke-dasharray="5 5" stroke-opacity=".65"/>
<polyline fill="none" stroke="currentColor" stroke-width="3" stroke-linejoin="round" points="{cpu_line}"/>
</svg>
<div class="legend"><span>← 90 секунд назад</span><span style="margin-left:auto">сейчас →</span></div>
</div>
<div class="box"><h2>СИСТЕМА</h2>
<div class="kv"><span>Компьютер</span><b>{host}</b></div>
<div class="kv"><span>Система</span><b>{os}</b></div>
<div class="kv"><span>Процессор</span><b>{cpu_model}</b></div>
<div class="kv"><span>Ядра</span><b>{cores}</b></div>
<div class="kv"><span>Память</span><b>{total_gb:.1} ГБ</b></div>
<div class="kv"><span>Диск {disk_name}</span><b>{disk_sub}</b></div>
<div class="kv"><span>Время работы</span><b>{uptime}</b></div>
<div class="kv"><span>Температура CPU</span><b>{temp_txt}</b></div>
</div>
<div class="foot"><span>SysMon 3.0 · Rust-порт · отчёт сформирован локально</span><span>Файл также сохранён в CSV для Excel</span></div>
</div></body></html>"##,
        date_str = date_str,
        score = score,
        blocks = bar_blocks(score),
        level_cls = level_cls,
        status_long = diag.status_long(),
        issues = issues,
        uptime = fmt_uptime(m.uptime_h * 3600.0),
        host = esc(&m.host),
        metrics_html = metrics_html,
        adv_html = adv_html,
        cpu_area = cpu_area,
        ram_line = ram_line,
        cpu_line = cpu_line,
        os = esc(&m.os),
        cpu_model = esc(&m.cpu_model),
        cores = m.cores,
        total_gb = m.total_gb,
        disk_name = esc(&m.disk_name),
        disk_sub = esc(&disk_sub),
        temp_txt = esc(&temp_txt),
    )
}

pub fn build_csv(snap: &Snapshot) -> String {
    let mut c = String::from("\u{FEFF}Имя;PID;ЦП %;Память МБ;Потоки\r\n");
    for p in &snap.procs {
        let name = p.name.replace('"', "\"\"");
        c.push_str(&format!(
            "\"{}\";{};{:.1};{:.1};{}\r\n",
            name,
            p.pid,
            p.cpu,
            p.mem as f64 / 1_048_576.0,
            p.threads
        ));
    }
    c
}

pub struct ReportFiles {
    pub html: PathBuf,
    pub csv: PathBuf,
}

/// Создаёт HTML и CSV в «Документы/SysMon» (или SYSMON_REPORT_DIR) и возвращает пути.
pub fn generate(
    snap: &Snapshot,
    diag: &Diagnosis,
    hist_cpu: &[f64],
    hist_ram: &[f64],
    hist_swap: &[f64],
    hist_disk: &[f64],
) -> Result<ReportFiles, String> {
    let dir = reports_dir();
    fs::create_dir_all(&dir).map_err(|e| format!("Не удалось создать папку отчётов: {e}"))?;
    let now = chrono::Local::now();
    let base = format!("sysmon_report_{}", now.format("%Y%m%d_%H%M"));
    let html_path = dir.join(format!("{base}.html"));
    let csv_path = dir.join(format!("{base}.csv"));
    let html = build_html(snap, diag, hist_cpu, hist_ram, hist_swap, hist_disk, now);
    let csv = build_csv(snap);
    fs::write(&html_path, html).map_err(|e| format!("Не удалось сохранить HTML: {e}"))?;
    fs::write(&csv_path, csv).map_err(|e| format!("Не удалось сохранить CSV: {e}"))?;
    Ok(ReportFiles {
        html: html_path,
        csv: csv_path,
    })
}

/// Открыть файл системным браузером (в тестах можно подменить xdg-open через PATH).
pub fn open_file(path: &Path) {
    if std::env::var_os("SYSMON_NO_OPEN").is_some() {
        return;
    }
    #[cfg(target_os = "linux")]
    {
        let _ = std::process::Command::new("xdg-open")
            .arg(path)
            .stdout(std::process::Stdio::null())
            .stderr(std::process::Stdio::null())
            .spawn();
    }
    #[cfg(target_os = "windows")]
    {
        let _ = std::process::Command::new("cmd")
            .args(["/C", "start", "", &path.to_string_lossy()])
            .spawn();
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::monitor::{diagnose, Metrics, Snapshot};

    fn sample() -> (Snapshot, crate::monitor::Diagnosis) {
        let mut m = Metrics::default();
        m.cpu = 12.0;
        m.ram = 55.0;
        m.swap = 30.0;
        m.disk = 25.0;
        m.disk_total_gb = 147.0;
        m.free_disk_gb = 112.0;
        m.total_gb = 7.7;
        m.cores = 4;
        m.host = "PC".into();
        m.os = "Linux".into();
        m.cpu_model = "Test CPU".into();
        m.temp_cpu = Some(55.0);
        let d = diagnose(&m);
        let snap = Snapshot {
            version: 1,
            metrics: m,
            ..Default::default()
        };
        (snap, d)
    }

    #[test]
    fn html_has_new_monochrome_design_and_temperature() {
        let (snap, diag) = sample();
        let html = build_html(
            &snap,
            &diag,
            &[10.0, 20.0],
            &[50.0, 55.0],
            &[],
            &[],
            chrono::Local::now(),
        );
        assert!(html.contains("ОТЧЁТ SYSMON"));
        assert!(html.contains("Температура CPU"));
        assert!(html.contains("55 °C"));
        assert!(html.contains("polyline"));
        assert!(!html.contains("#3b6bf5"));
        assert!(!html.contains("#8b5cf6"));
    }

    #[test]
    fn csv_has_expected_header_and_rows() {
        let (mut snap, _) = sample();
        snap.procs.push(crate::monitor::ProcInfo {
            pid: 42,
            name: "test\"proc".into(),
            cpu: 1.5,
            mem: 10 * 1_048_576,
            threads: 3,
        });
        let csv = build_csv(&snap);
        assert!(csv.starts_with("\u{FEFF}Имя;PID;ЦП %;Память МБ;Потоки\r\n"));
        assert!(csv.contains("\"test\"\"proc\";42;1.5;10.0;3"));
    }
}
