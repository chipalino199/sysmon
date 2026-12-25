//! Общие элементы оформления SysMon (Rust-порт): темы, шрифты, мелкие помощники рисования.
use eframe::egui::{
    self, Align2, Color32, FontData, FontDefinitions, FontFamily, FontId, Painter, Pos2, Rect,
    Stroke,
};

pub const PIXEL: &str = "pixel";
pub const BODY: &str = "body";

#[derive(Clone, Copy)]
pub struct Theme {
    pub bg: Color32,
    pub card: Color32,
    pub card2: Color32,
    pub text: Color32,
    pub dim: Color32,
    pub line: Color32,
    pub accent: Color32,
    pub accent2: Color32,
    pub good: Color32,
    pub warn: Color32,
    pub bad: Color32,
}

const fn rgb(r: u8, g: u8, b: u8) -> Color32 {
    Color32::from_rgb(r, g, b)
}

pub const LIGHT: Theme = Theme {
    bg: rgb(0xF2, 0xF2, 0xF2),
    card: rgb(0xFF, 0xFF, 0xFF),
    card2: rgb(0xE4, 0xE4, 0xE4),
    text: rgb(0x0A, 0x0A, 0x0A),
    dim: rgb(0x4A, 0x4A, 0x4A),
    line: rgb(0x0A, 0x0A, 0x0A),
    accent: rgb(0x0A, 0x0A, 0x0A),
    accent2: rgb(0x0A, 0x0A, 0x0A),
    good: rgb(0x0A, 0x0A, 0x0A),
    warn: rgb(0x0A, 0x0A, 0x0A),
    bad: rgb(0x0A, 0x0A, 0x0A),
};

pub const DARK: Theme = Theme {
    bg: rgb(0x0A, 0x0A, 0x0A),
    card: rgb(0x0A, 0x0A, 0x0A),
    card2: rgb(0x26, 0x26, 0x26),
    text: rgb(0xFF, 0xFF, 0xFF),
    dim: rgb(0xB8, 0xB8, 0xB8),
    line: rgb(0xFF, 0xFF, 0xFF),
    accent: rgb(0xFF, 0xFF, 0xFF),
    accent2: rgb(0xFF, 0xFF, 0xFF),
    good: rgb(0xFF, 0xFF, 0xFF),
    warn: rgb(0xFF, 0xFF, 0xFF),
    bad: rgb(0xFF, 0xFF, 0xFF),
};

pub fn mix(a: Color32, b: Color32, t: f32) -> Color32 {
    let t = t.clamp(0.0, 1.0);
    let f = |x: u8, y: u8| (x as f32 + (y as f32 - x as f32) * t + 0.5) as u8;
    Color32::from_rgba_unmultiplied(
        f(a.r(), b.r()),
        f(a.g(), b.g()),
        f(a.b(), b.b()),
        f(a.a(), b.a()),
    )
}

pub fn lerp_theme(a: &Theme, b: &Theme, t: f32) -> Theme {
    Theme {
        bg: mix(a.bg, b.bg, t),
        card: mix(a.card, b.card, t),
        card2: mix(a.card2, b.card2, t),
        text: mix(a.text, b.text, t),
        dim: mix(a.dim, b.dim, t),
        line: mix(a.line, b.line, t),
        accent: mix(a.accent, b.accent, t),
        accent2: mix(a.accent2, b.accent2, t),
        good: mix(a.good, b.good, t),
        warn: mix(a.warn, b.warn, t),
        bad: mix(a.bad, b.bad, t),
    }
}

pub fn alpha(c: Color32, a: f32) -> Color32 {
    let a = a.clamp(0.0, 1.0);
    Color32::from_rgba_unmultiplied(c.r(), c.g(), c.b(), (a * 255.0 + 0.5) as u8)
}

pub fn setup_fonts(ctx: &egui::Context) {
    let mut fonts = FontDefinitions::default();
    fonts.font_data.insert(
        PIXEL.to_owned(),
        FontData::from_static(include_bytes!("../assets/PressStart2P.ttf")),
    );
    fonts.font_data.insert(
        BODY.to_owned(),
        FontData::from_static(include_bytes!("../assets/Handjet.ttf")),
    );
    fonts
        .families
        .entry(FontFamily::Name(PIXEL.into()))
        .or_default()
        .insert(0, PIXEL.to_owned());
    let body = fonts
        .families
        .entry(FontFamily::Name(BODY.into()))
        .or_default();
    body.insert(0, BODY.to_owned());
    body.push("Ubuntu-Light".to_owned());
    body.push("NotoEmoji-Regular".to_owned());
    // крупные заголовки — Press Start 2P, остальное — Handjet (как в C++-версии)
    let prop = fonts.families.entry(FontFamily::Proportional).or_default();
    prop.insert(0, BODY.to_owned());
    prop.push(PIXEL.to_owned());
    let mono = fonts.families.entry(FontFamily::Monospace).or_default();
    mono.insert(0, BODY.to_owned());
    mono.push(PIXEL.to_owned());
    ctx.set_fonts(fonts);
}

/// Размер шрифта: крупные жирные надписи набираются Press Start 2P (0.64×), остальные — Handjet (1.16×).
pub fn font(px: f32, bold: bool, scale: f32) -> FontId {
    if bold && px >= 15.5 * scale {
        FontId::new((px * 0.64).max(7.0), FontFamily::Name(PIXEL.into()))
    } else {
        FontId::new((px * 1.16).max(7.5), FontFamily::Name(BODY.into()))
    }
}

pub fn text_w(p: &Painter, s: &str, px: f32, bold: bool, scale: f32) -> f32 {
    if s.is_empty() {
        return 0.0;
    }
    p.layout_no_wrap(s.to_owned(), font(px, bold, scale), Color32::WHITE)
        .size()
        .x
}

/// Текст, выровненный по вертикальному центру прямоугольника.
/// align: 0 — слева, 1 — по центру, 2 — справа.
pub fn text(
    p: &Painter,
    s: &str,
    r: Rect,
    px: f32,
    bold: bool,
    color: Color32,
    align: u8,
    scale: f32,
) {
    if s.is_empty() || r.width() <= 0.0 {
        return;
    }
    let fid = font(px, bold, scale);
    let (anchor, pos) = match align {
        1 => (Align2::CENTER_CENTER, r.center()),
        2 => (Align2::RIGHT_CENTER, Pos2::new(r.right(), r.center().y)),
        _ => (Align2::LEFT_CENTER, Pos2::new(r.left(), r.center().y)),
    };
    p.text(pos, anchor, s, fid, color);
}

/// Многострочный текст с переносом от левого верхнего угла; возвращает высоту.
pub fn text_wrap(
    p: &Painter,
    s: &str,
    pos: Pos2,
    width: f32,
    px: f32,
    bold: bool,
    color: Color32,
    scale: f32,
) -> f32 {
    if s.is_empty() || width <= 0.0 {
        return 0.0;
    }
    let g = p.layout(s.to_owned(), font(px, bold, scale), color, width);
    let h = g.size().y;
    p.galley(pos, g, color);
    h
}

pub fn wrap_h(p: &Painter, s: &str, width: f32, px: f32, bold: bool, scale: f32) -> f32 {
    if s.is_empty() || width <= 0.0 {
        return 0.0;
    }
    p.layout(s.to_owned(), font(px, bold, scale), Color32::WHITE, width)
        .size()
        .y
}

pub fn fill(p: &Painter, r: Rect, color: Color32) {
    p.rect_filled(r, 0.0, color);
}

pub fn frame(p: &Painter, r: Rect, color: Color32, width: f32) {
    p.rect_stroke(r, 0.0, Stroke::new(width, color));
}

/// Пиксельный квадрат вместо круга (как в C++-версии).
pub fn pixel_circle(p: &Painter, c: Pos2, r: f32, color: Color32) {
    let q = r * 0.86;
    fill(
        p,
        Rect::from_center_size(c, egui::vec2(2.0 * q, 2.0 * q)),
        color,
    );
}

pub fn card(p: &Painter, r: Rect, t: &Theme, shadow: bool) {
    if shadow {
        for k in 1..=3 {
            let o = k as f32 * 2.0;
            fill(
                p,
                Rect::from_min_size(
                    r.min + egui::vec2(o * 0.5, o * 0.55),
                    r.size() + egui::vec2(o, o),
                ),
                alpha(Color32::BLACK, 0.06 / k as f32),
            );
        }
    }
    fill(p, r, t.card);
    frame(p, r, t.card2, 1.0);
}

pub fn status_chip(p: &Painter, t: &Theme, x: f32, y: f32, s: &str, level: f32, scale: f32) -> f32 {
    let w = text_w(p, s, 11.5 * scale, true, scale) + 18.0 * scale;
    let h = 22.0 * scale;
    let hot = s == "Критично";
    let c = if level <= 1.0 { t.accent } else { t.bad };
    let r = Rect::from_min_size(Pos2::new(x, y), egui::vec2(w, h));
    fill(
        p,
        r,
        if hot {
            c
        } else if s == "Внимание" {
            alpha(c, 0.14)
        } else {
            Color32::TRANSPARENT
        },
    );
    frame(p, r, c, 2.0);
    text(
        p,
        s,
        r,
        11.5 * scale,
        true,
        if hot { t.card } else { c },
        1,
        scale,
    );
    w
}

/// Маскот «Пиксель» (24×24), тот же спрайт, что в C++-версии.
pub const MASCOT: [[u32; 24]; 3] = [
    [
        0x001800, 0x003C00, 0x001800, 0x001800, 0x0FFFF0, 0x1FFFF8, 0x1C0038, 0x19FF98, 0x1BFFD8,
        0x1B3CD8, 0x7B3CDE, 0x7BFFDE, 0x7BBDDE, 0x1BC3D8, 0x19FF98, 0x1C0038, 0x1FFFF8, 0x1C3EB8,
        0x0FFFF0, 0x00C300, 0x00C300, 0x03C3C0, 0x03C3C0, 0x000000,
    ],
    [
        0x001800, 0x003C00, 0x001800, 0x001800, 0x0FFFF0, 0x1FFFF8, 0x1C0038, 0x19FF98, 0x1B3CD8,
        0x1BFFD8, 0x7B3CDE, 0x7B3CDE, 0x7BFFDE, 0x1BC3D8, 0x19FF98, 0x1C0038, 0x1FFFF8, 0x1C3EB8,
        0x0FFFF0, 0x00C300, 0x00C300, 0x03C3C0, 0x03C3C0, 0x000000,
    ],
    [
        0x001800, 0x003C00, 0x001800, 0x001800, 0x0FFFF0, 0x1FFFF8, 0x1C0038, 0x19FF98, 0x1ABD58,
        0x1B7ED8, 0x7ABD5E, 0x7BFFDE, 0x7BC3DE, 0x1BBDD8, 0x19FF98, 0x1C0038, 0x1FFFF8, 0x1C3EB8,
        0x0FFFF0, 0x00C300, 0x00C300, 0x03C3C0, 0x03C3C0, 0x000000,
    ],
];

pub fn logo_mark(p: &Painter, pos: Pos2, size: f32, color: Color32, mood: usize) {
    let rect = Rect::from_min_size(pos, egui::vec2(size, size));
    fill(p, rect, color);
    let lum = (color.r() as u32 + color.g() as u32 + color.b() as u32) / 3;
    let ink = if lum > 127 {
        rgb(0x0A, 0x0A, 0x0A)
    } else {
        rgb(0xFF, 0xFF, 0xFF)
    };
    let cell = (size / 24.0).floor().max(1.0);
    let ox = pos.x + (size - 24.0 * cell) / 2.0;
    let oy = pos.y + (size - 24.0 * cell) / 2.0;
    for row in 0..24 {
        for c in 0..24 {
            if MASCOT[mood % 3][row] & (1u32 << c) != 0 {
                fill(
                    p,
                    Rect::from_min_size(
                        Pos2::new(ox + c as f32 * cell, oy + row as f32 * cell),
                        egui::vec2(cell, cell),
                    ),
                    ink,
                );
            }
        }
    }
}

/// SVG-маскот для HTML-отчёта (светлая тема: тёмные пиксели на прозрачном фоне).
pub fn mascot_svg(color: &str) -> String {
    let mut s = String::from("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"96\" height=\"96\" shape-rendering=\"crispEdges\">");
    for row in 0..24 {
        for c in 0..24 {
            if MASCOT[0][row] & (1u32 << c) != 0 {
                s.push_str(&format!(
                    "<rect x=\"{}\" y=\"{}\" width=\"1\" height=\"1\" fill=\"{}\"/>",
                    c, row, color
                ));
            }
        }
    }
    s.push_str("</svg>");
    s
}
