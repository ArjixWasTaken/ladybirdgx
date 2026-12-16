/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Opera GX mods: extensions whose manifest has a "mod" object, which describes how they restyle the browser (colors,
//! wallpapers, music, sounds, cursors and more) instead of running scripts. Their packages are CRX3 files (see crx.rs),
//! and their IDs are made from the public key of their manifest, as Chromium makes the IDs of its extensions.
//!
//! The browser does not apply mods yet. It reads them, checks that the files they name are in their packages, and
//! tells what they hold.

use serde_json::{Map, Value};

use libcrypto_rust::{ShaHashKind, sha_digest};

use super::manifest::{CRX_KEY_ID_SUFFIX, ManifestError};

type Result<T> = std::result::Result<T, ManifestError>;

/// The longest public key that an ID is made from, in bytes. RSA keys of 4096 bits are about 550 bytes long.
const MAX_KEY_LENGTH: usize = 4096;
/// The most files that a mod may name.
pub const MAX_REFERENCED_PATHS: usize = 4096;

/// Whether the text is a CRX ID: 32 letters from "a" to "p", as Chromium writes the 128 bits of one.
pub fn is_valid_crx_id(text: &str) -> bool {
    text.len() == 32 && text.bytes().all(|byte| (b'a'..=b'p').contains(&byte))
}

// Decodes base64 as the "key" of a manifest has it: the standard alphabet, with or without padding, and with ASCII
// whitespace anywhere, which Chromium allows as keys are often wrapped.
fn decode_base64(text: &str) -> Option<Vec<u8>> {
    let mut sextets = Vec::with_capacity(text.len());
    let mut padding = 0;
    for byte in text.bytes() {
        let sextet = match byte {
            b'A'..=b'Z' => byte - b'A',
            b'a'..=b'z' => byte - b'a' + 26,
            b'0'..=b'9' => byte - b'0' + 52,
            b'+' => 62,
            b'/' => 63,
            b'=' => {
                padding += 1;
                continue;
            }
            b' ' | b'\t' | b'\n' | b'\r' | b'\x0c' => continue,
            _ => return None,
        };
        // NB: Padding ends the data.
        if padding > 0 {
            return None;
        }
        sextets.push(u32::from(sextet));
    }
    if padding > 2 || sextets.len() % 4 == 1 || (padding > 0 && (sextets.len() + padding) % 4 != 0) {
        return None;
    }
    let mut bytes = Vec::with_capacity(sextets.len() * 3 / 4);
    for chunk in sextets.chunks(4) {
        let bits = chunk.iter().fold(0u32, |bits, sextet| (bits << 6) | sextet) << (6 * (4 - chunk.len()));
        let chunk_bytes = bits.to_be_bytes();
        bytes.extend(&chunk_bytes[1..chunk.len()]);
    }
    Some(bytes)
}

/// The CRX ID of the public key, given in base64 as the "key" of a manifest is: the first 128 bits of the key's SHA-256
/// digest, with each 4 bits written as a letter from "a" to "p".
/// https://source.chromium.org/chromium/chromium/src/+/main:components/crx_file/id_util.cc
pub fn crx_id_from_key(key: &str) -> std::result::Result<String, &'static str> {
    let key = decode_base64(key).ok_or("The key is not base64")?;
    if key.is_empty() {
        return Err("The key is empty");
    }
    if key.len() > MAX_KEY_LENGTH {
        return Err("The key is too long");
    }
    let digest = sha_digest(ShaHashKind::Sha256, &key).map_err(|_| "The key could not be hashed")?;
    Ok(digest
        .iter()
        .take(16)
        .flat_map(|byte| [byte >> 4, byte & 0xf])
        .map(|nibble| char::from(b'a' + nibble))
        .collect())
}

/// Whether the manifest's JSON object is that of a GX mod.
pub fn is_gx_mod_manifest(object: &Map<String, Value>) -> bool {
    matches!(object.get("mod"), Some(Value::Object(_)))
}

/// The ID that the "key" of a GX mod's manifest gives it, as "<CRX ID>@crx", if the manifest is that of a GX mod and
/// has a key. Other extensions get no ID from their key, as only mods are installed by their CRX IDs.
pub fn declared_crx_id(object: &Map<String, Value>) -> Result<Option<String>> {
    if !is_gx_mod_manifest(object) {
        return Ok(None);
    }
    match object.get("key") {
        None | Some(Value::Null) => Ok(None),
        Some(Value::String(key)) => {
            let crx_id = crx_id_from_key(key).map_err(|message| ManifestError::new("key", message))?;
            Ok(Some(format!("{crx_id}{CRX_KEY_ID_SUFFIX}")))
        }
        Some(_) => Err(ManifestError::new("key", "Expected a string")),
    }
}

/// The CRX ID in an ID that declared_crx_id() made, if it is one.
pub fn crx_id_of(id: &str) -> Option<&str> {
    id.strip_suffix(CRX_KEY_ID_SUFFIX)
        .filter(|crx_id| is_valid_crx_id(crx_id))
}

/// The host of the GX store's API, which tells where the package of a mod is.
pub const STORE_API_HOST: &str = "api.gx.me";

/// The URL that asks the GX store's API where the package of the mod with the CRX ID is, in Chromium's update protocol.
/// https://chromium.googlesource.com/chromium/src/+/main/docs/updater/protocol_3_1.md
pub fn update_check_url(crx_id: &str) -> Option<String> {
    is_valid_crx_id(crx_id)
        .then(|| format!("https://{STORE_API_HOST}/store/mods/update?x=id%3D{crx_id}%26v%3D0.0.0.0%26uc"))
}

/// What an update check tells of a mod: the URL of its package, and its version.
#[derive(Clone, Debug, Eq, PartialEq)]
pub struct UpdateCheck {
    pub codebase: String,
    pub version: String,
}

/// The most bytes of an update check's response that are read.
pub const MAX_UPDATE_CHECK_LENGTH: usize = 64 * 1024;

// The value of the attribute of the XML element's start tag, with its entities decoded. The tag is the text between
// "<" and ">", which an attribute value of an update check never has, as the protocol escapes them.
fn attribute(tag: &str, name: &str) -> Option<String> {
    let mut rest = tag;
    while let Some(index) = rest.find(name) {
        let before = rest[..index].chars().next_back();
        rest = &rest[index + name.len()..];
        if !before.is_some_and(char::is_whitespace) {
            continue;
        }
        let Some(value) = rest.trim_start().strip_prefix('=') else {
            continue;
        };
        let value = value.trim_start();
        let quote = value.chars().next().filter(|quote| *quote == '"' || *quote == '\'')?;
        let value = &value[1..];
        let end = value.find(quote)?;
        return decode_entities(&value[..end]);
    }
    None
}

// Decodes the entities that XML predefines, and numeric ones. Any other entity makes the text invalid.
fn decode_entities(text: &str) -> Option<String> {
    let mut decoded = String::with_capacity(text.len());
    let mut rest = text;
    while let Some(index) = rest.find('&') {
        decoded.push_str(&rest[..index]);
        rest = &rest[index + 1..];
        let end = rest.find(';')?;
        let entity = &rest[..end];
        rest = &rest[end + 1..];
        let character = match entity {
            "amp" => '&',
            "lt" => '<',
            "gt" => '>',
            "quot" => '"',
            "apos" => '\'',
            _ => {
                let number = entity.strip_prefix('#')?;
                let code_point = match number.strip_prefix('x') {
                    Some(hex) => u32::from_str_radix(hex, 16).ok()?,
                    None => number.parse().ok()?,
                };
                char::from_u32(code_point)?
            }
        };
        decoded.push(character);
    }
    decoded.push_str(rest);
    Some(decoded)
}

/// Reads where the package of the mod with the CRX ID is from the response of an update check, which is XML in
/// Chromium's update protocol: <gupdate><app appid="..."><updatecheck codebase="..." version="..."/></app></gupdate>.
/// Only what is needed is read, as the browser has no use for the rest.
pub fn parse_update_response(xml: &str, crx_id: &str) -> std::result::Result<UpdateCheck, String> {
    if xml.len() > MAX_UPDATE_CHECK_LENGTH {
        return Err("The response is too long".to_owned());
    }
    let tags = || {
        xml.split('<').skip(1).map(|piece| {
            let end = piece.find('>');
            (end.map(|end| &piece[..end]), piece)
        })
    };
    let mut in_app = false;
    for (tag, _) in tags() {
        let Some(tag) = tag else {
            return Err("The response is not valid XML".to_owned());
        };
        let name = tag
            .split(|c: char| c.is_whitespace() || c == '/')
            .next()
            .unwrap_or_default();
        match name {
            "app" => in_app = attribute(tag, "appid").as_deref() == Some(crx_id),
            "/app" => in_app = false,
            "updatecheck" if in_app => {
                if let Some(status) = attribute(tag, "status")
                    && status != "ok"
                {
                    return Err(format!("The store has no package for the mod: {status}"));
                }
                let codebase = attribute(tag, "codebase").ok_or("The response names no package")?;
                let version = attribute(tag, "version").unwrap_or_default();
                return Ok(UpdateCheck { codebase, version });
            }
            _ => {}
        }
    }
    Err("The store does not know the mod".to_owned())
}

/// A color, as GX mods give theirs.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Hsl {
    pub hue: f64,
    pub saturation: f64,
    pub lightness: f64,
}

#[derive(Clone, Debug, PartialEq)]
pub struct ThemeColors {
    pub accent: Option<Hsl>,
    pub secondary_base: Option<Hsl>,
}

#[derive(Clone, Debug, PartialEq)]
pub struct ThemeVariant {
    pub id: String,
    pub name: String,
    pub dark: Option<ThemeColors>,
    pub light: Option<ThemeColors>,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct WallpaperUiSettings {
    pub background_opacity: Option<f64>,
    pub background_blur: Option<f64>,
    pub islands_opacity: Option<f64>,
    pub vignette_strength: Option<f64>,
    pub focus_mode: Option<bool>,
}

#[derive(Clone, Debug, PartialEq)]
pub struct WallpaperMode {
    /// An image or a video.
    pub image: String,
    pub first_frame: Option<String>,
    pub image_mobile: Option<String>,
    pub text_color: Option<String>,
    pub text_shadow: Option<String>,
    pub speeddial_position: Option<String>,
    pub ui_settings: WallpaperUiSettings,
}

#[derive(Clone, Debug, PartialEq)]
pub struct WallpaperVariant {
    pub id: String,
    pub name: String,
    pub dark: Option<WallpaperMode>,
    pub light: Option<WallpaperMode>,
}

/// Background music, as layers of one loop that play together, more of them as the user does more.
#[derive(Clone, Debug, PartialEq)]
pub struct MusicVariant {
    pub id: String,
    pub name: String,
    pub tracks: Vec<String>,
}

/// Sounds for events such as "CLICK" or "TYPING_LETTER", in the order that the manifest gives the events. An event can
/// have several sounds, of which one plays.
#[derive(Clone, Debug, PartialEq)]
pub struct SoundsVariant {
    pub id: String,
    pub name: String,
    pub sounds: Vec<(String, Vec<String>)>,
}

#[derive(Clone, Debug, PartialEq)]
pub struct CursorItem {
    pub path: String,
    /// What the cursor is for, such as "POINTER" or "I_BEAM".
    pub kind: String,
}

#[derive(Clone, Debug, PartialEq)]
pub struct CursorSet {
    pub id: String,
    pub name: String,
    pub preview: Option<String>,
    pub items: Vec<CursorItem>,
}

/// Images of the browser's UI that the mod replaces, by what they are, such as "sidebar_history_button".
#[derive(Clone, Debug, PartialEq)]
pub struct ImageOverrides {
    pub id: String,
    pub name: String,
    pub images: Vec<(String, String)>,
}

/// A variant that is one file, such as a splash screen or an app icon.
#[derive(Clone, Debug, PartialEq)]
pub struct PathVariant {
    pub id: String,
    pub name: String,
    pub path: String,
}

/// How a shader animates: its frame counter runs from 0 to `steps` over `duration` seconds, then again.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct ShaderAnimation {
    pub duration: f64,
    pub steps: f64,
}

/// A shader, which draws the page through a Skia runtime effect in SkSL, from a file of the mod.
#[derive(Clone, Debug, PartialEq)]
pub struct ShaderVariant {
    pub id: String,
    pub name: String,
    pub path: String,
    pub animation: Option<ShaderAnimation>,
}

/// The most shaders that a mod offers.
pub const MAX_SHADERS: usize = 64;

#[derive(Clone, Debug, PartialEq)]
pub struct Stickers {
    pub id: String,
    pub name: String,
    pub images: Vec<String>,
    pub preview: Option<String>,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct GxModFlavor {
    pub features: Vec<String>,
    pub hash: Option<String>,
    pub parent_hash: Option<String>,
}

/// What the "mod" object of a GX mod's manifest holds. Each part is a list of variants, of which the user picks one.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct GxMod {
    pub schema_version: u64,
    pub flavor: GxModFlavor,
    pub theme: Vec<ThemeVariant>,
    pub wallpaper: Vec<WallpaperVariant>,
    pub background_music: Vec<MusicVariant>,
    pub browser_sounds: Vec<SoundsVariant>,
    pub keyboard_sounds: Vec<SoundsVariant>,
    pub cursors: Vec<CursorSet>,
    pub image_overrides: Vec<ImageOverrides>,
    pub mobile_image_overrides: Vec<ImageOverrides>,
    pub splash_screen: Vec<PathVariant>,
    pub app_icon: Vec<PathVariant>,
    pub stickers: Vec<Stickers>,
    pub shaders: Vec<ShaderVariant>,
    /// The parts of the payload that the browser does not know, such as fonts, as the manifest has them.
    pub other: Map<String, Value>,
    /// The largest of the icons of the manifest that is an image, which shows the mod where a variant has no preview
    /// of its own, as a page style.
    pub icon: Option<String>,
}

/// The largest icon of a manifest that is an image, by its path.
fn largest_icon(manifest: &Map<String, Value>) -> Option<String> {
    manifest
        .get("icons")?
        .as_object()?
        .iter()
        .filter_map(|(size, path)| Some((size.parse::<u32>().ok()?, path.as_str()?)))
        .filter(|(_, path)| is_image_path(path))
        .max_by_key(|(size, _)| *size)
        .map(|(_, path)| path.trim_start_matches('/').to_owned())
}

// Reads the values of a JSON object of a mod, naming each key it finds fault with by its path from the manifest.
#[derive(Clone, Copy)]
struct Object<'a> {
    map: &'a Map<String, Value>,
    path: &'a str,
}

impl<'a> Object<'a> {
    fn key_path(&self, key: &str) -> String {
        format!("{}.{key}", self.path)
    }

    fn value(&self, key: &str) -> Option<&'a Value> {
        self.map.get(key).filter(|value| !value.is_null())
    }

    fn string(&self, key: &str) -> Result<Option<String>> {
        match self.value(key) {
            None => Ok(None),
            Some(Value::String(string)) => Ok(Some(string.clone())),
            Some(_) => Err(ManifestError::new(self.key_path(key), "Expected a string")),
        }
    }

    fn required_string(&self, key: &str) -> Result<String> {
        self.string(key)?
            .ok_or_else(|| ManifestError::new(self.key_path(key), "Required, but missing"))
    }

    // NB: Mods give the IDs and names of their variants as strings, but a number is taken as its text.
    fn label(&self, key: &str) -> Result<String> {
        match self.value(key) {
            None => Ok(String::new()),
            Some(Value::String(string)) => Ok(string.clone()),
            Some(Value::Number(number)) => Ok(number.to_string()),
            Some(_) => Err(ManifestError::new(self.key_path(key), "Expected a string")),
        }
    }

    fn number(&self, key: &str) -> Result<Option<f64>> {
        match self.value(key) {
            None => Ok(None),
            Some(Value::Number(number)) => Ok(number.as_f64()),
            Some(_) => Err(ManifestError::new(self.key_path(key), "Expected a number")),
        }
    }

    fn boolean(&self, key: &str) -> Result<Option<bool>> {
        match self.value(key) {
            None => Ok(None),
            Some(Value::Bool(value)) => Ok(Some(*value)),
            Some(_) => Err(ManifestError::new(self.key_path(key), "Expected a boolean")),
        }
    }

    fn with_object<T>(&self, key: &str, read: impl FnOnce(Object<'_>) -> Result<T>) -> Result<Option<T>> {
        match self.value(key) {
            None => Ok(None),
            Some(Value::Object(map)) => read(Object {
                map,
                path: &self.key_path(key),
            })
            .map(Some),
            Some(_) => Err(ManifestError::new(self.key_path(key), "Expected an object")),
        }
    }

    fn string_list(&self, key: &str) -> Result<Vec<String>> {
        let Some(value) = self.value(key) else {
            return Ok(Vec::new());
        };
        let Value::Array(values) = value else {
            return Err(ManifestError::new(self.key_path(key), "Expected an array of strings"));
        };
        values
            .iter()
            .enumerate()
            .map(|(index, value)| match value {
                Value::String(string) => Ok(string.clone()),
                _ => Err(ManifestError::new(
                    format!("{}[{index}]", self.key_path(key)),
                    "Expected a string",
                )),
            })
            .collect()
    }

    // Reads a list of objects, of which a missing one is an empty list.
    fn objects<T>(&self, key: &str, read: impl Fn(Object<'_>) -> Result<T>) -> Result<Vec<T>> {
        let Some(value) = self.value(key) else {
            return Ok(Vec::new());
        };
        let Value::Array(values) = value else {
            return Err(ManifestError::new(self.key_path(key), "Expected an array of objects"));
        };
        values
            .iter()
            .enumerate()
            .map(|(index, value)| {
                let path = format!("{}[{index}]", self.key_path(key));
                match value {
                    Value::Object(map) => read(Object { map, path: &path }),
                    _ => Err(ManifestError::new(path, "Expected an object")),
                }
            })
            .collect()
    }

    // Reads an object whose values are strings, in the order that the manifest gives them.
    fn string_map(&self, key: &str) -> Result<Vec<(String, String)>> {
        let Some(value) = self.value(key) else {
            return Ok(Vec::new());
        };
        let Value::Object(map) = value else {
            return Err(ManifestError::new(self.key_path(key), "Expected an object"));
        };
        map.iter()
            .filter(|(_, value)| !value.is_null())
            .map(|(name, value)| match value {
                Value::String(string) => Ok((name.clone(), string.clone())),
                _ => Err(ManifestError::new(
                    format!("{}.{name}", self.key_path(key)),
                    "Expected a string",
                )),
            })
            .collect()
    }

    // Reads an object whose values are lists of strings, in the order that the manifest gives them.
    fn string_list_map(&self, key: &str) -> Result<Vec<(String, Vec<String>)>> {
        let Some(value) = self.value(key) else {
            return Ok(Vec::new());
        };
        let Value::Object(map) = value else {
            return Err(ManifestError::new(self.key_path(key), "Expected an object"));
        };
        let object = Object {
            map,
            path: &self.key_path(key),
        };
        map.keys()
            .map(|name| Ok((name.clone(), object.string_list(name)?)))
            .collect()
    }
}

fn read_hsl(object: Object<'_>) -> Result<Hsl> {
    let component = |key: &str| {
        object
            .number(key)?
            .ok_or_else(|| ManifestError::new(object.key_path(key), "Required, but missing"))
    };
    Ok(Hsl {
        hue: component("h")?,
        saturation: component("s")?,
        lightness: component("l")?,
    })
}

fn read_theme_colors(object: Object<'_>) -> Result<ThemeColors> {
    Ok(ThemeColors {
        accent: object.with_object("gx_accent", read_hsl)?,
        secondary_base: object.with_object("gx_secondary_base", read_hsl)?,
    })
}

fn read_wallpaper_mode(object: Object<'_>) -> Result<WallpaperMode> {
    let ui_settings = object
        .with_object("ui_settings", |settings| {
            Ok(WallpaperUiSettings {
                background_opacity: settings.number("background_opacity")?,
                background_blur: settings.number("background_blur")?,
                islands_opacity: settings.number("islands_opacity")?,
                vignette_strength: settings.number("vignette_strength")?,
                focus_mode: settings.boolean("focus_mode")?,
            })
        })?
        .unwrap_or_default();
    Ok(WallpaperMode {
        image: object.required_string("image")?,
        first_frame: object.string("first_frame")?,
        image_mobile: object.string("image_mobile")?,
        text_color: object.string("text_color")?,
        text_shadow: object.string("text_shadow")?,
        speeddial_position: object.string("speeddial_position")?,
        ui_settings,
    })
}

fn read_sounds(object: Object<'_>) -> Result<SoundsVariant> {
    Ok(SoundsVariant {
        id: object.label("id")?,
        name: object.label("name")?,
        sounds: object.string_list_map("sounds")?,
    })
}

fn read_image_overrides(object: Object<'_>) -> Result<ImageOverrides> {
    Ok(ImageOverrides {
        id: object.label("id")?,
        name: object.label("name")?,
        images: object.string_map("images")?,
    })
}

fn read_path_variant(object: Object<'_>) -> Result<PathVariant> {
    Ok(PathVariant {
        id: object.label("id")?,
        name: object.label("name")?,
        path: object.required_string("path")?,
    })
}

/// The keys of the payload that GxMod reads. The others are kept as they are, in GxMod::other.
const KNOWN_PAYLOAD_KEYS: &[&str] = &[
    "theme",
    "wallpaper",
    "background_music",
    "browser_sounds",
    "keyboard_sounds",
    "cursors",
    "image_overrides",
    "mobile_image_overrides",
    "splash_screen",
    "app_icon",
    "stickers",
    "shaders",
];

// Mods of the first schema give each part of the payload as one variant rather than as a list of them: the theme and
// the wallpaper as their object, the browser and keyboard sounds as the object of their events, and the music as the
// list of its tracks. Such a part becomes a list of that one variant, with the ID "0", so that the browser reads every
// mod the same way, whatever its schema says, as mods mix both.
fn normalize_payload(payload: &Map<String, Value>) -> Map<String, Value> {
    let mut normalized = payload.clone();
    for key in KNOWN_PAYLOAD_KEYS {
        let Some(value) = normalized.get_mut(*key) else {
            continue;
        };
        // NB: The shaders of a mod of the first schema are an object of them, each under its name. One that names its
        //     file itself is the only shader.
        if let ("shaders", Value::Object(shaders)) = (*key, &*value) {
            if !shaders.contains_key("path") {
                let variants = shaders
                    .iter()
                    .map(|(name, shader)| {
                        let mut variant = shader.as_object().cloned().unwrap_or_default();
                        variant
                            .entry("id".to_owned())
                            .or_insert_with(|| Value::String(name.clone()));
                        variant
                            .entry("name".to_owned())
                            .or_insert_with(|| Value::String(name.clone()));
                        Value::Object(variant)
                    })
                    .collect();
                *value = Value::Array(variants);
                continue;
            }
        }
        let variant = match (*key, &*value) {
            ("background_music", Value::Array(tracks)) if !tracks.is_empty() && tracks.iter().all(Value::is_string) => {
                let mut variant = Map::new();
                variant.insert("tracks".to_owned(), Value::Array(tracks.clone()));
                variant
            }
            ("browser_sounds" | "keyboard_sounds", Value::Object(events)) if !events.contains_key("sounds") => {
                let mut variant = Map::new();
                variant.insert("sounds".to_owned(), Value::Object(events.clone()));
                variant
            }
            (_, Value::Object(object)) => object.clone(),
            _ => continue,
        };
        let mut variant = variant;
        variant
            .entry("id".to_owned())
            .or_insert_with(|| Value::String("0".to_owned()));
        *value = Value::Array(vec![Value::Object(variant)]);
    }
    normalized
}

impl GxMod {
    /// Reads the "mod" object of the manifest's JSON object, if it has one. Parts that the browser knows must have the
    /// types it expects, while parts and keys that it does not know are left alone, as mods gain new ones.
    pub fn from_manifest(object: &Map<String, Value>) -> Result<Option<Self>> {
        let Some(value) = object.get("mod") else {
            return Ok(None);
        };
        let Value::Object(map) = value else {
            return Err(ManifestError::new("mod", "Expected an object"));
        };
        let root = Object { map, path: "mod" };
        let schema_version = match root.value("schema_version") {
            None => return Err(ManifestError::new("mod.schema_version", "Required, but missing")),
            Some(value) => value
                .as_u64()
                .ok_or_else(|| ManifestError::new("mod.schema_version", "Expected an integer"))?,
        };
        let flavor = root
            .with_object("flavor", |flavor| {
                Ok(GxModFlavor {
                    features: flavor.string_list("features")?,
                    hash: flavor.string("hash")?,
                    parent_hash: flavor.string("parent_hash")?,
                })
            })?
            .unwrap_or_default();
        let icon = largest_icon(object);
        let payload = root
            .with_object("payload", |payload| {
                let normalized = normalize_payload(payload.map);
                let payload = Object {
                    map: &normalized,
                    path: payload.path,
                };
                let mut other = Map::new();
                for (key, value) in payload.map {
                    if !KNOWN_PAYLOAD_KEYS.contains(&key.as_str()) {
                        other.insert(key.clone(), value.clone());
                    }
                }
                Ok(Self {
                    schema_version,
                    flavor: flavor.clone(),
                    theme: payload.objects("theme", |theme| {
                        Ok(ThemeVariant {
                            id: theme.label("id")?,
                            name: theme.label("name")?,
                            dark: theme.with_object("dark", read_theme_colors)?,
                            light: theme.with_object("light", read_theme_colors)?,
                        })
                    })?,
                    wallpaper: payload.objects("wallpaper", |wallpaper| {
                        Ok(WallpaperVariant {
                            id: wallpaper.label("id")?,
                            name: wallpaper.label("name")?,
                            dark: wallpaper.with_object("dark", read_wallpaper_mode)?,
                            light: wallpaper.with_object("light", read_wallpaper_mode)?,
                        })
                    })?,
                    background_music: payload.objects("background_music", |music| {
                        Ok(MusicVariant {
                            id: music.label("id")?,
                            name: music.label("name")?,
                            tracks: music.string_list("tracks")?,
                        })
                    })?,
                    browser_sounds: payload.objects("browser_sounds", read_sounds)?,
                    keyboard_sounds: payload.objects("keyboard_sounds", read_sounds)?,
                    cursors: payload.objects("cursors", |cursors| {
                        Ok(CursorSet {
                            id: cursors.label("id")?,
                            name: cursors.label("name")?,
                            preview: cursors.string("preview")?,
                            items: cursors.objects("items", |item| {
                                Ok(CursorItem {
                                    path: item.required_string("path")?,
                                    kind: item.required_string("type")?,
                                })
                            })?,
                        })
                    })?,
                    image_overrides: payload.objects("image_overrides", read_image_overrides)?,
                    mobile_image_overrides: payload.objects("mobile_image_overrides", read_image_overrides)?,
                    splash_screen: payload.objects("splash_screen", read_path_variant)?,
                    app_icon: payload.objects("app_icon", read_path_variant)?,
                    stickers: payload.objects("stickers", |stickers| {
                        Ok(Stickers {
                            id: stickers.label("id")?,
                            name: stickers.label("name")?,
                            images: stickers.string_list("images")?,
                            preview: stickers.string("preview")?,
                        })
                    })?,
                    shaders: {
                        let mut shaders =
                            payload.objects("shaders", |shader| {
                                Ok(ShaderVariant {
                                    id: shader.label("id")?,
                                    name: shader.label("name")?,
                                    path: shader.required_string("path")?,
                                    animation: shader
                                        .with_object("animation", |animation| {
                                            let duration = animation.number("duration")?.unwrap_or(0.0);
                                            let steps = animation.number("steps")?.unwrap_or(0.0);
                                            Ok((duration.is_finite()
                                                && duration > 0.0
                                                && steps.is_finite()
                                                && steps > 0.0)
                                                .then_some(ShaderAnimation { duration, steps }))
                                        })?
                                        .flatten(),
                                })
                            })?;
                        shaders.truncate(MAX_SHADERS);
                        shaders
                    },
                    other,
                    icon: icon.clone(),
                })
            })?
            .ok_or_else(|| ManifestError::new("mod.payload", "Required, but missing"))?;
        Ok(Some(payload))
    }

    /// The files that the mod names, each with the key that names it, such as
    /// ("mod.payload.wallpaper[0].dark.image", "wallpaper/animated_dark.webm"). Parts that the browser does not know
    /// are left out, as it cannot tell which of their strings are files.
    pub fn referenced_paths(&self) -> Vec<(String, &str)> {
        let mut paths = Vec::new();
        let base = "mod.payload";
        for (index, variant) in self.wallpaper.iter().enumerate() {
            for (mode_name, mode) in [("dark", &variant.dark), ("light", &variant.light)] {
                let Some(mode) = mode else { continue };
                let key = format!("{base}.wallpaper[{index}].{mode_name}");
                paths.push((format!("{key}.image"), mode.image.as_str()));
                if let Some(path) = &mode.first_frame {
                    paths.push((format!("{key}.first_frame"), path.as_str()));
                }
                if let Some(path) = &mode.image_mobile {
                    paths.push((format!("{key}.image_mobile"), path.as_str()));
                }
            }
        }
        for (index, variant) in self.background_music.iter().enumerate() {
            for (track_index, track) in variant.tracks.iter().enumerate() {
                paths.push((
                    format!("{base}.background_music[{index}].tracks[{track_index}]"),
                    track.as_str(),
                ));
            }
        }
        for (part, variants) in [
            ("browser_sounds", &self.browser_sounds),
            ("keyboard_sounds", &self.keyboard_sounds),
        ] {
            for (index, variant) in variants.iter().enumerate() {
                for (event, sounds) in &variant.sounds {
                    for (sound_index, sound) in sounds.iter().enumerate() {
                        paths.push((
                            format!("{base}.{part}[{index}].sounds.{event}[{sound_index}]"),
                            sound.as_str(),
                        ));
                    }
                }
            }
        }
        for (index, cursors) in self.cursors.iter().enumerate() {
            if let Some(preview) = &cursors.preview {
                paths.push((format!("{base}.cursors[{index}].preview"), preview.as_str()));
            }
            for (item_index, item) in cursors.items.iter().enumerate() {
                paths.push((
                    format!("{base}.cursors[{index}].items[{item_index}].path"),
                    item.path.as_str(),
                ));
            }
        }
        for (part, variants) in [
            ("image_overrides", &self.image_overrides),
            ("mobile_image_overrides", &self.mobile_image_overrides),
        ] {
            for (index, variant) in variants.iter().enumerate() {
                for (name, path) in &variant.images {
                    paths.push((format!("{base}.{part}[{index}].images.{name}"), path.as_str()));
                }
            }
        }
        for (part, variants) in [("splash_screen", &self.splash_screen), ("app_icon", &self.app_icon)] {
            for (index, variant) in variants.iter().enumerate() {
                paths.push((format!("{base}.{part}[{index}].path"), variant.path.as_str()));
            }
        }
        for (index, stickers) in self.stickers.iter().enumerate() {
            for (image_index, image) in stickers.images.iter().enumerate() {
                paths.push((
                    format!("{base}.stickers[{index}].images[{image_index}]"),
                    image.as_str(),
                ));
            }
            if let Some(preview) = &stickers.preview {
                paths.push((format!("{base}.stickers[{index}].preview"), preview.as_str()));
            }
        }
        for (index, shader) in self.shaders.iter().enumerate() {
            paths.push((format!("{base}.shaders[{index}].path"), shader.path.as_str()));
        }
        paths
    }

    /// What the mod holds, one line for each part, in words that the browser's UI shows, such as
    /// "Background music (4 layers)".
    pub fn contents(&self) -> Vec<String> {
        fn counted(name: &str, count: usize, singular: &str, plural: &str) -> String {
            if count == 1 {
                format!("{name} (1 {singular})")
            } else {
                format!("{name} ({count} {plural})")
            }
        }
        let mut lines = Vec::new();
        if !self.theme.is_empty() {
            lines.push("Theme colors".to_owned());
        }
        if !self.wallpaper.is_empty() {
            let is_animated = self.wallpaper.iter().any(|variant| {
                [&variant.dark, &variant.light].into_iter().flatten().any(|mode| {
                    let image = mode.image.to_ascii_lowercase();
                    image.ends_with(".webm") || image.ends_with(".mp4")
                })
            });
            lines.push(if is_animated { "Animated wallpaper" } else { "Wallpaper" }.to_owned());
        }
        if let Some(layers) = self.background_music.iter().map(|variant| variant.tracks.len()).max() {
            lines.push(counted("Background music", layers, "layer", "layers"));
        }
        if !self.browser_sounds.is_empty() {
            lines.push("Browser sounds".to_owned());
        }
        if !self.keyboard_sounds.is_empty() {
            lines.push("Keyboard sounds".to_owned());
        }
        if !self.cursors.is_empty() {
            lines.push(counted("Cursors", self.cursors.len(), "set", "sets"));
        }
        if !self.image_overrides.is_empty() {
            lines.push("Icons".to_owned());
        }
        if !self.splash_screen.is_empty() {
            lines.push("Splash screen".to_owned());
        }
        if let Some(count) = self.stickers.iter().map(|stickers| stickers.images.len()).max() {
            lines.push(counted("Stickers", count, "sticker", "stickers"));
        }
        if !self.app_icon.is_empty() {
            lines.push("App icon".to_owned());
        }
        if !self.shaders.is_empty() {
            lines.push(counted("Shaders", self.shaders.len(), "shader", "shaders"));
        }
        if !self.other.is_empty() {
            let names: Vec<String> = self.other.keys().map(|key| key.replace('_', " ")).collect();
            lines.push(format!("Other: {}", names.join(", ")));
        }
        lines
    }
}

/// A group of the features of mods, as the browser shows them.
#[derive(Clone, Copy, Debug, Eq, Hash, Ord, PartialEq, PartialOrd)]
pub enum GxCategory {
    Effects,
    Interface,
    Sounds,
}

impl GxCategory {
    pub const ALL: [Self; 3] = [Self::Effects, Self::Interface, Self::Sounds];

    pub fn key(self) -> &'static str {
        match self {
            Self::Effects => "effects",
            Self::Interface => "interface",
            Self::Sounds => "sounds",
        }
    }

    pub fn display_name(self) -> &'static str {
        match self {
            Self::Effects => "Effects",
            Self::Interface => "Interface",
            Self::Sounds => "Sounds",
        }
    }
}

/// A feature that mods provide, of which the user picks one variant, from any installed mod, or none. The keys are
/// stable, as the profile keeps the user's choices by them.
#[derive(Clone, Copy, Debug, Eq, Hash, Ord, PartialEq, PartialOrd)]
pub enum GxFeature {
    Shaders,
    WebModding,
    Wallpaper,
    Theme,
    Fonts,
    Icons,
    SplashScreen,
    Cursors,
    Stickers,
    AppIcon,
    BackgroundMusic,
    BrowserSounds,
    KeyboardSounds,
}

/// A variant of a feature that a mod provides.
#[derive(Clone, Debug, PartialEq)]
pub struct VariantInfo {
    pub id: String,
    /// The name of the variant, or none if the mod gives it none.
    pub name: Option<String>,
    pub preview: Preview,
}

/// What shows a variant before it is picked.
#[derive(Clone, Debug, PartialEq)]
pub enum Preview {
    /// Nothing but the kind of the feature.
    None,
    /// An image in the mod's package, by its path.
    Image(String),
    /// Colors, as CSS colors, for the dark and the light theme.
    Colors { dark: Vec<String>, light: Vec<String> },
}

// Whether the path names an image that a page can show.
fn is_image_path(path: &str) -> bool {
    let path = path.to_ascii_lowercase();
    [".png", ".jpg", ".jpeg", ".webp", ".gif", ".svg"]
        .iter()
        .any(|extension| path.ends_with(extension))
}

fn image_preview(path: Option<&str>) -> Preview {
    match path {
        Some(path) if is_image_path(path) => Preview::Image(path.to_owned()),
        _ => Preview::None,
    }
}

/// How a file of a wallpaper shows, by its extension: as a video or an image, with its MIME type. A file of another type is
/// not shown, so that a mod cannot have the browser serve markup or scripts as its wallpaper.
pub fn wallpaper_media_type(path: &str) -> Option<(WallpaperMedia, &'static str)> {
    let extension = path.rsplit_once('.')?.1.to_ascii_lowercase();
    Some(match extension.as_str() {
        "webm" => (WallpaperMedia::Video, "video/webm"),
        "mp4" => (WallpaperMedia::Video, "video/mp4"),
        "jpg" | "jpeg" => (WallpaperMedia::Image, "image/jpeg"),
        "png" => (WallpaperMedia::Image, "image/png"),
        "webp" => (WallpaperMedia::Image, "image/webp"),
        "gif" => (WallpaperMedia::Image, "image/gif"),
        _ => return None,
    })
}

/// An entry of a mod's page styles: style sheets of the mod for the pages that its match patterns match, as the CSS of
/// a content script. Each entry is a variant of web modding, by its ID or its place.
#[derive(Clone, Debug, PartialEq)]
pub struct PageStyle {
    pub id: String,
    /// The name that the mod gives the style, if any.
    pub name: Option<String>,
    pub css: Vec<String>,
    pub matches: Vec<String>,
}

const MAX_PAGE_STYLES: usize = 16;
const MAX_PAGE_STYLE_FILES: usize = 16;
const MAX_PAGE_STYLE_MATCHES: usize = 32;

/// The site of the page styles that match no site in particular, as "<all_urls>" or "https://*/*" do.
pub const ALL_SITES: &str = "*";

/// The site that a match pattern names, as a user knows it: "https://*.opera.com/*" as "opera.com", or ALL_SITES; none
/// for what is no match pattern.
pub fn site_of_match_pattern(pattern: &str) -> Option<String> {
    if pattern == "<all_urls>" {
        return Some(ALL_SITES.to_owned());
    }
    let (_, rest) = pattern.split_once("://")?;
    let host = rest.split('/').next().unwrap_or_default();
    let host = host.split(':').next().unwrap_or_default();
    let host = host.trim_start_matches("*.").trim_start_matches("www.");
    if host.is_empty() || host == "*" {
        return Some(ALL_SITES.to_owned());
    }
    Some(host.to_ascii_lowercase())
}

/// The sites that match patterns name, once each, in their order.
pub fn sites_of_match_patterns(patterns: &[String]) -> Vec<String> {
    let mut sites = Vec::new();
    for pattern in patterns {
        let Some(site) = site_of_match_pattern(pattern) else {
            continue;
        };
        if !sites.contains(&site) {
            sites.push(site);
        }
    }
    sites
}

/// The ID of the variant of web modding that is the page style with the ID, for the site: each site that a page style
/// restyles is picked on its own.
pub fn site_variant_id(style_id: &str, site: &str) -> String {
    format!("{style_id}|{site}")
}

/// The ID of the page style and the site of a variant of web modding.
pub fn split_site_variant_id(variant_id: &str) -> Option<(&str, &str)> {
    variant_id.rsplit_once('|')
}

impl PageStyle {
    /// The style, for the pages of the site alone.
    pub fn for_site(&self, site: &str) -> Self {
        Self {
            matches: self
                .matches
                .iter()
                .filter(|pattern| site_of_match_pattern(pattern).as_deref() == Some(site))
                .cloned()
                .collect(),
            ..self.clone()
        }
    }
}

/// The MIME type of a sound of a mod, by its extension. A file of another type is not played.
pub fn sound_media_type(path: &str) -> Option<&'static str> {
    let extension = path.rsplit_once('.')?.1.to_ascii_lowercase();
    Some(match extension.as_str() {
        "mp3" => "audio/mpeg",
        "ogg" => "audio/ogg",
        "wav" => "audio/wav",
        _ => return None,
    })
}

/// Whether a mod's name of a sound's event, such as "TAB_INSERT", is one that the browser can put in a URL.
pub fn is_valid_sound_event(event: &str) -> bool {
    let mut characters = event.chars();
    characters.next().is_some_and(|first| first.is_ascii_uppercase())
        && event.len() <= 32
        && characters.all(|character| character.is_ascii_uppercase() || character.is_ascii_digit() || character == '_')
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum WallpaperMedia {
    Video,
    Image,
}

/// The longest value of a mod's CSS, such as a text color, that the browser keeps.
pub const MAX_CSS_VALUE_LENGTH: usize = 64;

/// A value of a mod for a CSS property, such as a color or a shadow, if it can be nothing more than one value: short, on
/// one line, and without anything that ends a declaration or a block, escapes, or loads a URL.
pub fn sanitize_css_value(value: &str) -> Option<String> {
    let value = value.trim();
    let forbidden = |c: char| matches!(c, ';' | '{' | '}' | '<' | '>' | '\\' | '"' | '\'' | '@') || c.is_control();
    if value.is_empty()
        || value.len() > MAX_CSS_VALUE_LENGTH
        || value.contains(forbidden)
        || value.to_ascii_lowercase().contains("url(")
    {
        return None;
    }
    Some(value.to_owned())
}

/// The colors of a theme for the dark and the light appearance. A mode that the mod leaves out takes those of the other,
/// and a color that a mode leaves out takes the other color of the mode. Nothing for a theme without colors.
pub fn complete_theme_colors(theme: &ThemeVariant) -> Option<(ThemeColors, ThemeColors)> {
    let complete = |colors: &ThemeColors| -> Option<ThemeColors> {
        let accent = colors.accent.or(colors.secondary_base)?;
        Some(ThemeColors {
            accent: Some(accent),
            secondary_base: Some(colors.secondary_base.unwrap_or(accent)),
        })
    };
    let dark = theme.dark.as_ref().and_then(complete);
    let light = theme.light.as_ref().and_then(complete);
    match (dark, light) {
        (Some(dark), Some(light)) => Some((dark, light)),
        (Some(dark), None) => Some((dark.clone(), dark)),
        (None, Some(light)) => Some((light.clone(), light)),
        (None, None) => None,
    }
}

/// The modes of a wallpaper for the dark and the light appearance, of which a missing one takes the other.
pub fn complete_wallpaper_modes(wallpaper: &WallpaperVariant) -> Option<(&WallpaperMode, &WallpaperMode)> {
    let dark = wallpaper.dark.as_ref().or(wallpaper.light.as_ref())?;
    let light = wallpaper.light.as_ref().unwrap_or(dark);
    Some((dark, light))
}

fn css_color(hsl: &Hsl) -> String {
    format!("hsl({} {}% {}%)", hsl.hue, hsl.saturation, hsl.lightness)
}

impl GxFeature {
    pub const ALL: [Self; 13] = [
        Self::Shaders,
        Self::WebModding,
        Self::Wallpaper,
        Self::Theme,
        Self::Fonts,
        Self::Icons,
        Self::SplashScreen,
        Self::Cursors,
        Self::Stickers,
        Self::AppIcon,
        Self::BackgroundMusic,
        Self::BrowserSounds,
        Self::KeyboardSounds,
    ];

    pub fn key(self) -> &'static str {
        match self {
            Self::Shaders => "shaders",
            Self::WebModding => "web_modding",
            Self::Wallpaper => "wallpaper",
            Self::Theme => "theme",
            Self::Fonts => "fonts",
            Self::Icons => "icons",
            Self::SplashScreen => "splash_screen",
            Self::Cursors => "cursors",
            Self::Stickers => "stickers",
            Self::AppIcon => "app_icon",
            Self::BackgroundMusic => "background_music",
            Self::BrowserSounds => "browser_sounds",
            Self::KeyboardSounds => "keyboard_sounds",
        }
    }

    pub fn from_key(key: &str) -> Option<Self> {
        Self::ALL.into_iter().find(|feature| feature.key() == key)
    }

    pub fn category(self) -> GxCategory {
        match self {
            Self::Shaders | Self::WebModding => GxCategory::Effects,
            Self::BackgroundMusic | Self::BrowserSounds | Self::KeyboardSounds => GxCategory::Sounds,
            _ => GxCategory::Interface,
        }
    }

    pub fn display_name(self) -> &'static str {
        match self {
            Self::Shaders => "Shaders",
            Self::WebModding => "Web modding",
            Self::Wallpaper => "Wallpaper",
            Self::Theme => "Theme",
            Self::Fonts => "Fonts",
            Self::Icons => "Icons",
            Self::SplashScreen => "Splash screen",
            Self::Cursors => "Cursors",
            Self::Stickers => "Stickers",
            Self::AppIcon => "App icon",
            Self::BackgroundMusic => "Background music",
            Self::BrowserSounds => "Browser sounds",
            Self::KeyboardSounds => "Keyboard sounds",
        }
    }

    // The keys of the payload that hold the feature, for the features that GxMod keeps in GxMod::other.
    // NB: The names of some of these are not known for certain, so each that GX mods are seen to use is listed.
    fn other_keys(self) -> &'static [&'static str] {
        match self {
            Self::WebModding => &["web_modding", "page_styles", "web_mods"],
            Self::Fonts => &["fonts"],
            _ => &[],
        }
    }
}

impl GxMod {
    /// The variants of the feature that the mod provides, in the order that its manifest gives them.
    pub fn variants(&self, feature: GxFeature) -> Vec<VariantInfo> {
        fn named(name: &str) -> Option<String> {
            (!name.is_empty()).then(|| name.to_owned())
        }
        let variant = |id: &str, name: &str, preview: Preview| VariantInfo {
            id: id.to_owned(),
            name: named(name),
            preview,
        };
        match feature {
            GxFeature::Wallpaper => self
                .wallpaper
                .iter()
                .map(|wallpaper| {
                    let modes = [&wallpaper.dark, &wallpaper.light];
                    let preview = modes
                        .iter()
                        .flat_map(|mode| mode.iter())
                        .find_map(|mode| match image_preview(mode.first_frame.as_deref()) {
                            Preview::None => match image_preview(Some(&mode.image)) {
                                Preview::None => None,
                                preview => Some(preview),
                            },
                            preview => Some(preview),
                        })
                        .unwrap_or(Preview::None);
                    variant(&wallpaper.id, &wallpaper.name, preview)
                })
                .collect(),
            GxFeature::Theme => self
                .theme
                .iter()
                .map(|theme| {
                    let colors = |colors: &Option<ThemeColors>| {
                        colors
                            .iter()
                            .flat_map(|colors| [&colors.accent, &colors.secondary_base])
                            .flatten()
                            .map(css_color)
                            .collect::<Vec<_>>()
                    };
                    let preview = Preview::Colors {
                        dark: colors(&theme.dark),
                        light: colors(&theme.light),
                    };
                    variant(&theme.id, &theme.name, preview)
                })
                .collect(),
            GxFeature::Icons => self
                .image_overrides
                .iter()
                .map(|icons| {
                    let path = icons
                        .images
                        .iter()
                        .map(|(_, path)| path.as_str())
                        .find(|path| is_image_path(path));
                    variant(&icons.id, &icons.name, image_preview(path))
                })
                .collect(),
            GxFeature::SplashScreen | GxFeature::AppIcon => {
                let variants = if feature == GxFeature::SplashScreen {
                    &self.splash_screen
                } else {
                    &self.app_icon
                };
                variants
                    .iter()
                    .map(|path| variant(&path.id, &path.name, image_preview(Some(&path.path))))
                    .collect()
            }
            GxFeature::Cursors => self
                .cursors
                .iter()
                .map(|cursors| variant(&cursors.id, &cursors.name, image_preview(cursors.preview.as_deref())))
                .collect(),
            GxFeature::Stickers => self
                .stickers
                .iter()
                .map(|stickers| {
                    let path = stickers
                        .preview
                        .as_deref()
                        .or(stickers.images.first().map(String::as_str));
                    variant(&stickers.id, &stickers.name, image_preview(path))
                })
                .collect(),
            GxFeature::BackgroundMusic => self
                .background_music
                .iter()
                .map(|music| variant(&music.id, &music.name, Preview::None))
                .collect(),
            GxFeature::BrowserSounds | GxFeature::KeyboardSounds => {
                let variants = if feature == GxFeature::BrowserSounds {
                    &self.browser_sounds
                } else {
                    &self.keyboard_sounds
                };
                variants
                    .iter()
                    .map(|sounds| variant(&sounds.id, &sounds.name, Preview::None))
                    .collect()
            }
            // NB: Each site that a page style restyles is a variant of its own, as the user picks a style for each site.
            GxFeature::WebModding => self
                .page_styles()
                .into_iter()
                .flat_map(|style| {
                    sites_of_match_patterns(&style.matches)
                        .into_iter()
                        .map(|site| {
                            variant(
                                &site_variant_id(&style.id, &site),
                                style.name.as_deref().unwrap_or(""),
                                image_preview(self.icon.as_deref()),
                            )
                        })
                        .collect::<Vec<_>>()
                })
                .collect(),
            GxFeature::Shaders => self
                .shaders
                .iter()
                .map(|shader| variant(&shader.id, &shader.name, Preview::None))
                .collect(),
            GxFeature::Fonts => {
                let Some(value) = feature.other_keys().iter().find_map(|key| self.other.get(*key)) else {
                    return Vec::new();
                };
                let Value::Array(values) = value else {
                    return vec![variant("0", "", Preview::None)];
                };
                values
                    .iter()
                    .enumerate()
                    .map(|(index, value)| {
                        let object = value.as_object();
                        let field = |key: &str| match object.and_then(|object| object.get(key)) {
                            Some(Value::String(text)) => Some(text.clone()),
                            Some(Value::Number(number)) => Some(number.to_string()),
                            _ => None,
                        };
                        let id = field("id").unwrap_or_else(|| index.to_string());
                        let name = field("name").unwrap_or_default();
                        variant(&id, &name, image_preview(field("preview").as_deref()))
                    })
                    .collect()
            }
        }
    }

    /// The page styles of the mod, from its payload, with only style sheets among their files.
    pub fn page_styles(&self) -> Vec<PageStyle> {
        let Some(Value::Array(entries)) = GxFeature::WebModding
            .other_keys()
            .iter()
            .find_map(|key| self.other.get(*key))
        else {
            return Vec::new();
        };
        entries
            .iter()
            .take(MAX_PAGE_STYLES)
            .enumerate()
            .filter_map(|(index, entry)| {
                let object = entry.as_object()?;
                let strings = |key: &str| -> Vec<String> {
                    object
                        .get(key)
                        .and_then(Value::as_array)
                        .map(|values| values.iter().filter_map(Value::as_str).map(str::to_owned).collect())
                        .unwrap_or_default()
                };
                let id = match object.get("id") {
                    Some(Value::String(id)) => id.clone(),
                    Some(Value::Number(id)) => id.to_string(),
                    _ => index.to_string(),
                };
                let css = strings("css")
                    .into_iter()
                    .filter(|path| path.to_ascii_lowercase().ends_with(".css"))
                    .take(MAX_PAGE_STYLE_FILES)
                    .collect();
                let matches = strings("matches").into_iter().take(MAX_PAGE_STYLE_MATCHES).collect();
                let name = object.get("name").and_then(Value::as_str).map(str::to_owned);
                Some(PageStyle { id, name, css, matches })
            })
            .collect()
    }

    /// The images that the previews of the mod's variants show.
    pub fn preview_paths(&self) -> Vec<String> {
        let mut paths = Vec::new();
        for feature in GxFeature::ALL {
            for variant in self.variants(feature) {
                if let Preview::Image(path) = variant.preview
                    && !paths.contains(&path)
                {
                    paths.push(path);
                }
            }
        }
        paths
    }
}

/// A mod of the GX store that the browser suggests.
#[derive(Clone, Debug, Eq, PartialEq)]
pub struct StoreSuggestion {
    pub crx_id: String,
    pub title: String,
    pub store_url: String,
    pub cover_url: Option<String>,
}

/// The longest listing of the GX store that is read, in bytes.
pub const MAX_STORE_LISTING_LENGTH: usize = 2 * 1024 * 1024;

fn is_slug(text: &str) -> bool {
    !text.is_empty()
        && text.len() <= 200
        && text
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || byte == b'-' || byte == b'_')
}

fn https_url(value: Option<&Value>) -> Option<String> {
    let url = value?.as_str()?;
    (url.starts_with("https://") && url.len() <= 2048 && !url.contains(['"', '<', '>', ' ', '\\']))
        .then(|| url.to_owned())
}

// The URL of an image of a mod of the listing: its first cover, or else the smallest of its images that is wide enough.
fn cover_url(store_mod: &Map<String, Value>) -> Option<String> {
    if let Some(cover) = store_mod
        .get("covers")
        .and_then(Value::as_array)
        .and_then(|covers| covers.first())
    {
        let url = https_url(Some(cover))
            .or_else(|| https_url(cover.get("url")))
            .or_else(|| {
                cover
                    .get("variants")
                    .and_then(Value::as_array)
                    .and_then(|variants| variants.iter().find_map(|variant| https_url(variant.get("url"))))
            });
        if url.is_some() {
            return url;
        }
    }
    let files = store_mod.get("contentFiles").and_then(Value::as_array)?;
    let mut best: Option<(u64, String)> = None;
    for variant in files
        .iter()
        .filter(|file| file.get("mediaType").and_then(Value::as_str) == Some("IMAGE"))
        .filter_map(|file| file.get("variants").and_then(Value::as_array))
        .flatten()
    {
        let is_image = variant
            .get("mimeType")
            .and_then(Value::as_str)
            .is_some_and(|mime| mime.starts_with("image/"));
        let width = variant.get("width").and_then(Value::as_u64).unwrap_or(0);
        let Some(url) = https_url(variant.get("url")).filter(|_| is_image && width >= 320) else {
            continue;
        };
        if best.as_ref().is_none_or(|(best_width, _)| width < *best_width) {
            best = Some((width, url));
        }
    }
    best.map(|(_, url)| url)
}

/// Reads the mods that a listing of the GX store's API gives, at most so many, without those that are installed.
/// https://api.gx.me/store/v3/mods
pub fn parse_store_listing(
    json: &str,
    installed_crx_ids: &[String],
    max: usize,
) -> std::result::Result<Vec<StoreSuggestion>, String> {
    if json.len() > MAX_STORE_LISTING_LENGTH {
        return Err("The listing is too long".to_owned());
    }
    let value: Value = serde_json::from_str(json).map_err(|_| "The listing is not JSON".to_owned())?;
    let mods = value
        .get("data")
        .and_then(|data| data.get("mods"))
        .and_then(Value::as_array)
        .ok_or("The listing has no mods")?;
    let mut suggestions = Vec::new();
    for store_mod in mods.iter().filter_map(Value::as_object) {
        if suggestions.len() >= max {
            break;
        }
        let text = |key: &str| store_mod.get(key).and_then(Value::as_str);
        let Some(crx_id) = text("crxId").filter(|id| is_valid_crx_id(id)) else {
            continue;
        };
        if installed_crx_ids.iter().any(|installed| installed == crx_id) {
            continue;
        }
        let (Some(short_id), Some(slug)) = (text("modShortId"), text("mangledTitle")) else {
            continue;
        };
        if !is_slug(short_id) || !is_slug(slug) {
            continue;
        }
        let title: String = text("title").unwrap_or_default().chars().take(100).collect();
        suggestions.push(StoreSuggestion {
            crx_id: crx_id.to_owned(),
            title,
            store_url: format!("https://store.gx.me/mods/{short_id}/{slug}/"),
            cover_url: cover_url(store_mod),
        });
    }
    Ok(suggestions)
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use serde_json::json;

    /// The key of the Anime mod of the GX store, whose CRX ID is iajhnnicpkigbcgacemjglkopjpiogak.
    pub(crate) const ANIME_KEY: &str = "MIICIjANBgkqhkiG9w0BAQEFAAOCAg8AMIICCgKCAgEAz8O/f/eTydJWH84NME77L7PJAYqIN739r6sbJZ0Y4pxlt3jYJqqDM/o+lFYf4Triwj+bUdxgO0az9ZzkezTN1nJ0xRarjL6bLyftdBxF5kx9/+4qwk5VYQ1V9iKGU3A1ZcixLjAQs9TKxtf9DHVF2JziNsHWV/6iZPDGQuVdPX26QUBIMyrDvqx4TRGyWr3dgf7zdQAE5Kg4fzsVk/l6eICjiFS4t5EBF9VxtCurlRItEYEjhljirdmdv03wHlg8mjnBF7PKKgNSTaKV8LY6yduihTUnN8RiZzeIMmy5O53BaacASzsqPZAFvUoybp6obJIxWAI8Jpc6NPhFasBn9fgkhlLQldjyiDTN9hni/uR7poNhE0TUZrAJ3/85O5ShzS3zNOm9suYM6xsPDhC9fgLUeZ7Mys9NlqyNvNNBYWCu74AWh9jHYBgYdF0zqG3BZPw7TBaJI2pzPJLqsuiucJn312BhD1+ATMLwRP5seG8OVgTAhWz9lyz+mME+Dr8cRuXXyPWd4MpnCg3M0o2s9OIgYlk+9yMjaWgj0kGawiVn9QU/GVBQGznmTd0D1K5wfKDFCei10rtm1Un7C/gtqj5DdsSfR4xpaOhNliOGPJX+cjDzJ2ai7aoN4uLYWgQzllyaX6fbT7T4Z72p9Ew+INVjR62L0BjnZflIW0/JMisCAwEAAQ==";

    /// A manifest like that of the Anime mod, with fewer files.
    pub(crate) fn anime_manifest() -> Value {
        json!({
            "manifest_version": 3,
            "name": "Anime",
            "version": "1.8",
            "key": ANIME_KEY,
            "update_url": "https://api.gx.me/store/mods/update",
            "developer": { "name": "Opera Software" },
            "mod": {
                "schema_version": 2,
                "flavor": { "features": [], "parent_hash": "d41d8cd98f00b204e9800998ecf8427e", "hash": "74be16979710d4c4e7c6647856088456" },
                "payload": {
                    "theme": [{ "id": "0", "name": "Anime",
                        "dark": { "gx_accent": { "h": 4, "s": 83, "l": 72 }, "gx_secondary_base": { "h": 20, "s": 27, "l": 32 } },
                        "light": { "gx_accent": { "h": 327, "s": 80, "l": 57 } } }],
                    "wallpaper": [{ "id": "0", "name": "Anime",
                        "dark": { "image": "wallpaper/animated_dark.webm", "first_frame": "wallpaper/first_frame_dark.jpg",
                            "text_color": "#f0f0f0", "speeddial_position": "top",
                            "ui_settings": { "background_opacity": 0, "vignette_strength": 35, "focus_mode": false } } }],
                    "background_music": [{ "id": "0", "name": "Anime", "tracks": ["music/layer1.mp3", "music/layer2.mp3"] }],
                    "browser_sounds": [{ "id": "0", "name": "Anime", "sounds": { "CLICK": ["sound/click.mp3"], "HOVER": ["sound/hover.mp3"] } }],
                    "cursors": [{ "id": "cursors_0", "name": "Dark", "preview": "cursors/dark/preview.png",
                        "items": [{ "path": "cursors/dark/pointer.cur", "type": "POINTER" }] }],
                    "image_overrides": [{ "id": "image_overrides_01", "name": "Anime",
                        "images": { "sidebar_history_button": "icons/gx_sidebar_history.json" } }],
                    "splash_screen": [{ "id": "splash_screen_01", "name": "Anime", "path": "splash/splash1.mp4" }],
                    "shaders": [{ "id": "0", "name": "Glow", "path": "shaders/glow.txt",
                        "animation": { "duration": 60, "steps": 3600 } }]
                }
            }
        })
    }

    /// The files that anime_manifest() names.
    pub(crate) const ANIME_FILES: &[&str] = &[
        "wallpaper/animated_dark.webm",
        "wallpaper/first_frame_dark.jpg",
        "music/layer1.mp3",
        "music/layer2.mp3",
        "sound/click.mp3",
        "sound/hover.mp3",
        "cursors/dark/preview.png",
        "cursors/dark/pointer.cur",
        "icons/gx_sidebar_history.json",
        "splash/splash1.mp4",
        "shaders/glow.txt",
    ];

    fn object_of(value: Value) -> Map<String, Value> {
        let Value::Object(object) = value else { panic!() };
        object
    }

    #[test]
    fn crx_ids_are_made_from_keys_as_chromium_makes_them() {
        assert_eq!(crx_id_from_key(ANIME_KEY).unwrap(), "iajhnnicpkigbcgacemjglkopjpiogak");
        assert!(is_valid_crx_id("iajhnnicpkigbcgacemjglkopjpiogak"));
        assert!(!is_valid_crx_id("iajhnnicpkigbcgacemjglkopjpiogaz"));
        assert!(!is_valid_crx_id("iajhnnicpkigbcgacemjglkopjpioga"));
        assert!(crx_id_from_key("not base64!").is_err());
        assert!(crx_id_from_key("").is_err());
    }

    #[test]
    fn base64_is_decoded_with_or_without_padding() {
        assert_eq!(decode_base64("TWFu").unwrap(), b"Man");
        assert_eq!(decode_base64("TWE=").unwrap(), b"Ma");
        assert_eq!(decode_base64("TWE").unwrap(), b"Ma");
        assert_eq!(decode_base64("TQ==").unwrap(), b"M");
        assert_eq!(decode_base64("T W\nF u").unwrap(), b"Man");
        assert_eq!(decode_base64("").unwrap(), b"");
        assert_eq!(decode_base64("T"), None);
        assert_eq!(decode_base64("TQ=a"), None);
        assert_eq!(decode_base64("TQ==="), None);
        assert_eq!(decode_base64("TQ="), None);
        assert_eq!(decode_base64("T-Q="), None);
    }

    #[test]
    fn only_mods_get_ids_from_their_keys() {
        let mut object = object_of(anime_manifest());
        assert_eq!(
            declared_crx_id(&object).unwrap().as_deref(),
            Some("iajhnnicpkigbcgacemjglkopjpiogak@crx")
        );
        assert_eq!(
            crx_id_of("iajhnnicpkigbcgacemjglkopjpiogak@crx"),
            Some("iajhnnicpkigbcgacemjglkopjpiogak")
        );
        assert_eq!(crx_id_of("name@example.com"), None);

        object.insert("key".to_owned(), json!(42));
        assert_eq!(declared_crx_id(&object).unwrap_err().key, "key");
        object.insert("key".to_owned(), json!("%%%"));
        assert_eq!(declared_crx_id(&object).unwrap_err().key, "key");
        object.remove("key");
        assert_eq!(declared_crx_id(&object).unwrap(), None);

        let mut object = object_of(anime_manifest());
        object.remove("mod");
        assert_eq!(declared_crx_id(&object).unwrap(), None);
    }

    #[test]
    fn the_parts_of_a_mod_are_read() {
        let gx_mod = GxMod::from_manifest(&object_of(anime_manifest())).unwrap().unwrap();
        assert_eq!(gx_mod.schema_version, 2);
        assert_eq!(gx_mod.flavor.hash.as_deref(), Some("74be16979710d4c4e7c6647856088456"));
        let dark = gx_mod.theme[0].dark.as_ref().unwrap();
        assert_eq!(
            dark.accent,
            Some(Hsl {
                hue: 4.0,
                saturation: 83.0,
                lightness: 72.0
            })
        );
        assert_eq!(gx_mod.theme[0].light.as_ref().unwrap().secondary_base, None);
        let wallpaper = gx_mod.wallpaper[0].dark.as_ref().unwrap();
        assert_eq!(wallpaper.image, "wallpaper/animated_dark.webm");
        assert_eq!(wallpaper.ui_settings.vignette_strength, Some(35.0));
        assert_eq!(wallpaper.ui_settings.focus_mode, Some(false));
        assert!(gx_mod.wallpaper[0].light.is_none());
        assert_eq!(gx_mod.background_music[0].tracks.len(), 2);
        let events: Vec<&str> = gx_mod.browser_sounds[0]
            .sounds
            .iter()
            .map(|(event, _)| event.as_str())
            .collect();
        assert_eq!(events, ["CLICK", "HOVER"]);
        assert_eq!(gx_mod.cursors[0].items[0].kind, "POINTER");
        assert_eq!(gx_mod.splash_screen[0].path, "splash/splash1.mp4");
        assert!(gx_mod.other.is_empty());
        assert_eq!(
            gx_mod.shaders,
            [ShaderVariant {
                id: "0".to_owned(),
                name: "Glow".to_owned(),
                path: "shaders/glow.txt".to_owned(),
                animation: Some(ShaderAnimation {
                    duration: 60.0,
                    steps: 3600.0
                }),
            }]
        );

        let mut paths: Vec<&str> = gx_mod.referenced_paths().into_iter().map(|(_, path)| path).collect();
        paths.sort_unstable();
        let mut expected = ANIME_FILES.to_vec();
        expected.sort_unstable();
        assert_eq!(paths, expected);

        assert_eq!(
            gx_mod.contents(),
            [
                "Theme colors",
                "Animated wallpaper",
                "Background music (2 layers)",
                "Browser sounds",
                "Cursors (1 set)",
                "Icons",
                "Splash screen",
                "Shaders (1 shader)",
            ]
        );
    }

    const ANIME_ID: &str = "iajhnnicpkigbcgacemjglkopjpiogak";

    #[test]
    fn update_checks_ask_for_valid_ids_only() {
        assert_eq!(
            update_check_url(ANIME_ID).unwrap(),
            "https://api.gx.me/store/mods/update?x=id%3Diajhnnicpkigbcgacemjglkopjpiogak%26v%3D0.0.0.0%26uc"
        );
        assert_eq!(update_check_url("../../evil"), None);
        assert_eq!(update_check_url("IAJHNNICPKIGBCGACEMJGLKOPJPIOGAK"), None);
    }

    #[test]
    fn the_package_of_a_mod_is_read_from_an_update_check() {
        // NB: This is what the GX store answered, with a shorter URL.
        let xml = r#"<?xml version="1.0" encoding="UTF-8" standalone="yes"?><gupdate xmlns="http://www.google.com/update2/response" protocol="2.0"><app appid="iajhnnicpkigbcgacemjglkopjpiogak"><updatecheck codebase="https://mods.store.gx.me/mods/605a8f04/mod.crx?9865506e" version="1.8.0"/></app></gupdate>"#;
        assert_eq!(
            parse_update_response(xml, ANIME_ID).unwrap(),
            UpdateCheck {
                codebase: "https://mods.store.gx.me/mods/605a8f04/mod.crx?9865506e".to_owned(),
                version: "1.8.0".to_owned(),
            }
        );

        let xml = r#"<gupdate><app appid="other"><updatecheck codebase="https://a/" version="1"/></app>
            <app  appid = 'iajhnnicpkigbcgacemjglkopjpiogak' ><updatecheck status="ok" version="2" codebase="https://b/x?a=1&amp;b=&#x32;"/></app></gupdate>"#;
        let check = parse_update_response(xml, ANIME_ID).unwrap();
        assert_eq!(check.codebase, "https://b/x?a=1&b=2");
        assert_eq!(check.version, "2");
    }

    #[test]
    fn update_checks_without_a_package_are_errors() {
        let error_of = |xml: &str| parse_update_response(xml, ANIME_ID).unwrap_err();
        assert!(error_of(r#"<gupdate protocol="2.0"/>"#).contains("does not know"));
        assert!(
            error_of(r#"<gupdate><app appid="other"><updatecheck codebase="https://a/"/></app></gupdate>"#)
                .contains("does not know")
        );
        assert!(error_of(r#"<gupdate><app appid="iajhnnicpkigbcgacemjglkopjpiogak"><updatecheck status="noupdate"/></app></gupdate>"#).contains("noupdate"));
        assert!(
            error_of(
                r#"<gupdate><app appid="iajhnnicpkigbcgacemjglkopjpiogak"><updatecheck version="1"/></app></gupdate>"#
            )
            .contains("no package")
        );
        assert!(
            error_of(r#"<gupdate><app appid="iajhnnicpkigbcgacemjglkopjpiogak"><updatecheck codebase="https://a"#)
                .contains("not valid")
        );
        assert!(
            error_of(r#"<app appid="iajhnnicpkigbcgacemjglkopjpiogak"><updatecheck codebase="&bogus;"/></app>"#)
                .contains("no package")
        );
        assert!(error_of(&"x".repeat(MAX_UPDATE_CHECK_LENGTH + 1)).contains("too long"));
    }

    #[test]
    fn the_features_of_a_mod_have_its_variants() {
        let gx_mod = GxMod::from_manifest(&object_of(anime_manifest())).unwrap().unwrap();
        let wallpaper = gx_mod.variants(GxFeature::Wallpaper);
        assert_eq!(wallpaper.len(), 1);
        assert_eq!(wallpaper[0].id, "0");
        assert_eq!(wallpaper[0].name.as_deref(), Some("Anime"));
        assert_eq!(
            wallpaper[0].preview,
            Preview::Image("wallpaper/first_frame_dark.jpg".to_owned())
        );
        let Preview::Colors { dark, light } = &gx_mod.variants(GxFeature::Theme)[0].preview else {
            panic!("a theme shows its colors");
        };
        assert_eq!(dark, &["hsl(4 83% 72%)", "hsl(20 27% 32%)"]);
        assert_eq!(light, &["hsl(327 80% 57%)"]);
        assert_eq!(
            gx_mod.variants(GxFeature::Cursors)[0].preview,
            Preview::Image("cursors/dark/preview.png".to_owned())
        );
        // NB: Neither a Lottie animation nor a video is an image that a page shows.
        assert_eq!(gx_mod.variants(GxFeature::Icons)[0].preview, Preview::None);
        assert_eq!(gx_mod.variants(GxFeature::SplashScreen)[0].preview, Preview::None);
        assert_eq!(gx_mod.variants(GxFeature::Shaders)[0].id, "0");
        assert_eq!(gx_mod.variants(GxFeature::Shaders)[0].name.as_deref(), Some("Glow"));
        assert!(gx_mod.variants(GxFeature::Fonts).is_empty());
        assert!(gx_mod.variants(GxFeature::KeyboardSounds).is_empty());
        assert_eq!(
            gx_mod.preview_paths(),
            ["wallpaper/first_frame_dark.jpg", "cursors/dark/preview.png"]
        );
    }

    #[test]
    fn features_have_stable_keys_and_categories() {
        for feature in GxFeature::ALL {
            assert_eq!(GxFeature::from_key(feature.key()), Some(feature));
        }
        assert_eq!(GxFeature::from_key("game_strips"), None);
        let count = |category| {
            GxFeature::ALL
                .iter()
                .filter(|feature| feature.category() == category)
                .count()
        };
        assert_eq!(
            [
                count(GxCategory::Effects),
                count(GxCategory::Interface),
                count(GxCategory::Sounds)
            ],
            [2, 8, 3]
        );
    }

    #[test]
    fn the_store_listing_gives_mods_that_are_not_installed() {
        let listing = json!({ "data": { "mods": [
            { "crxId": ANIME_ID, "modShortId": "8x5hvv", "mangledTitle": "anime", "title": "Anime" },
            { "crxId": "abcdefghijklmnopabcdefghijklmnop", "modShortId": "6yc9zd", "mangledTitle": "-", "title": "???",
              "covers": [{ "url": "https://mods.store.gx.me/cover.webp" }] },
            { "crxId": "bbcdefghijklmnopabcdefghijklmnop", "modShortId": "../x", "mangledTitle": "a", "title": "Bad" },
            { "crxId": "not an id", "modShortId": "a", "mangledTitle": "a", "title": "Bad" },
            { "crxId": "cbcdefghijklmnopabcdefghijklmnop", "modShortId": "c", "mangledTitle": "c", "title": "C",
              "covers": [{ "url": "http://insecure/cover.png" }],
              "contentFiles": [{ "mediaType": "IMAGE", "variants": [
                  { "mimeType": "image/webp", "width": 1920, "url": "https://mods.store.gx.me/big.webp" },
                  { "mimeType": "image/webp", "width": 640, "url": "https://mods.store.gx.me/small.webp" },
                  { "mimeType": "image/webp", "width": 100, "url": "https://mods.store.gx.me/tiny.webp" }] }] },
            { "crxId": "dbcdefghijklmnopabcdefghijklmnop", "modShortId": "d", "mangledTitle": "d", "title": "D" }
        ] } })
        .to_string();
        let suggestions = parse_store_listing(&listing, &[ANIME_ID.to_owned()], 2).unwrap();
        assert_eq!(suggestions.len(), 2);
        assert_eq!(suggestions[0].store_url, "https://store.gx.me/mods/6yc9zd/-/");
        assert_eq!(
            suggestions[0].cover_url.as_deref(),
            Some("https://mods.store.gx.me/cover.webp")
        );
        assert_eq!(suggestions[1].title, "C");
        assert_eq!(
            suggestions[1].cover_url.as_deref(),
            Some("https://mods.store.gx.me/small.webp")
        );
        assert!(parse_store_listing("{}", &[], 4).is_err());
        assert!(parse_store_listing("nope", &[], 4).is_err());
    }

    #[test]
    fn a_manifest_without_a_mod_has_none() {
        let mut object = object_of(anime_manifest());
        object.remove("mod");
        assert_eq!(GxMod::from_manifest(&object).unwrap(), None);
    }

    #[test]
    fn parts_of_the_wrong_type_are_refused_with_their_keys() {
        let error_of = |change: &dyn Fn(&mut Value)| {
            let mut manifest = anime_manifest();
            change(&mut manifest);
            GxMod::from_manifest(&object_of(manifest)).unwrap_err()
        };
        assert_eq!(error_of(&|m| m["mod"] = json!(1)).key, "mod");
        assert_eq!(
            error_of(&|m| m["mod"]["payload"]["wallpaper"] = json!("x")).key,
            "mod.payload.wallpaper"
        );
        assert_eq!(
            error_of(&|m| m["mod"]["payload"]["wallpaper"][0]["dark"]["image"] = json!(3)).key,
            "mod.payload.wallpaper[0].dark.image"
        );
        assert_eq!(
            error_of(&|m| m["mod"]["payload"]["cursors"][0]["items"][0] = json!({ "path": "a.cur" })).key,
            "mod.payload.cursors[0].items[0].type"
        );
        assert_eq!(
            error_of(&|m| m["mod"]["payload"]["browser_sounds"][0]["sounds"]["CLICK"] = json!([1])).key,
            "mod.payload.browser_sounds[0].sounds.CLICK[0]"
        );
        assert_eq!(
            error_of(&|m| m["mod"]["payload"]["theme"][0]["dark"]["gx_accent"]["h"] = json!("4")).key,
            "mod.payload.theme[0].dark.gx_accent.h"
        );
        assert_eq!(
            error_of(&|m| m["mod"]["schema_version"] = json!("2")).key,
            "mod.schema_version"
        );
        assert_eq!(
            error_of(&|m| {
                m["mod"].as_object_mut().unwrap().remove("payload");
            })
            .key,
            "mod.payload"
        );
    }

    #[test]
    fn numbers_are_taken_as_the_ids_and_names_of_variants() {
        let mut manifest = anime_manifest();
        manifest["mod"]["payload"]["theme"][0]["id"] = json!(7);
        let gx_mod = GxMod::from_manifest(&object_of(manifest)).unwrap().unwrap();
        assert_eq!(gx_mod.theme[0].id, "7");
    }

    #[test]
    fn css_values_of_mods_are_single_values() {
        assert_eq!(sanitize_css_value(" #f0f0f0 "), Some("#f0f0f0".to_owned()));
        assert_eq!(
            sanitize_css_value("0 1px 2px rgba(0, 0, 0, 0.5)"),
            Some("0 1px 2px rgba(0, 0, 0, 0.5)".to_owned())
        );
        for value in [
            "red; background: blue",
            "red}body{",
            "url(x)",
            "URL(x)",
            "a\\62",
            "",
            "\"x\"",
            "@import",
        ] {
            assert_eq!(sanitize_css_value(value), None, "{value}");
        }
        assert_eq!(sanitize_css_value(&"a".repeat(MAX_CSS_VALUE_LENGTH + 1)), None);
    }

    #[test]
    fn wallpapers_are_only_videos_and_images() {
        assert_eq!(
            wallpaper_media_type("a/b.WEBM"),
            Some((WallpaperMedia::Video, "video/webm"))
        );
        assert_eq!(
            wallpaper_media_type("a.jpeg"),
            Some((WallpaperMedia::Image, "image/jpeg"))
        );
        for path in ["a.svg", "a.html", "a.js", "webm"] {
            assert_eq!(wallpaper_media_type(path), None, "{path}");
        }
    }

    #[test]
    fn a_theme_without_a_mode_or_a_color_takes_the_other() {
        let hsl = |hue| Hsl {
            hue,
            saturation: 50.0,
            lightness: 50.0,
        };
        let theme = ThemeVariant {
            id: "0".to_owned(),
            name: "T".to_owned(),
            dark: None,
            light: Some(ThemeColors {
                accent: None,
                secondary_base: Some(hsl(10.0)),
            }),
        };
        let (dark, light) = complete_theme_colors(&theme).unwrap();
        assert_eq!(dark, light);
        assert_eq!(light.accent, Some(hsl(10.0)));
        let empty = ThemeVariant {
            light: Some(ThemeColors {
                accent: None,
                secondary_base: None,
            }),
            ..theme
        };
        assert_eq!(complete_theme_colors(&empty), None);
    }

    #[test]
    fn sounds_are_only_audio_and_events_are_plain_names() {
        assert_eq!(sound_media_type("sound/a.MP3"), Some("audio/mpeg"));
        assert_eq!(sound_media_type("a.wav"), Some("audio/wav"));
        assert_eq!(sound_media_type("a.html"), None);
        assert!(is_valid_sound_event("TAB_INSERT"));
        assert!(is_valid_sound_event("A1"));
        for event in ["", "tab", "_X", "A/B", "A B", &"A".repeat(33)] {
            assert!(!is_valid_sound_event(event), "{event}");
        }
    }

    // The manifest of a mod of the GX store of the first schema, which gives each part as one variant.
    fn first_schema_manifest() -> Value {
        json!({
            "manifest_version": 3,
            "name": "First",
            "version": "0.9.1",
            "mod": {
                "license": "license.txt",
                "schema_version": 1,
                "payload": {
                    "background_music": ["music/track_1.mp3"],
                    "browser_sounds": { "CLICK": ["sound/click.mp3"], "TAB_INSERT": ["sound/new_tab.mp3"] },
                    "keyboard_sounds": {
                        "TYPING_LETTER": ["keyboard/letter_1.wav", "keyboard/letter_2.wav"],
                        "TYPING_ENTER": ["keyboard/enter.wav"]
                    },
                    "page_styles": [{ "css": ["webmodding/opera.css"], "matches": ["https://*.opera.com/*"] }],
                    "theme": {
                        "dark": { "gx_accent": { "h": 266, "s": 58, "l": 79 }, "gx_secondary_base": { "h": 266, "s": 20, "l": 95 } },
                        "light": { "gx_accent": { "h": 266, "s": 58, "l": 79 } }
                    },
                    "wallpaper": {
                        "dark": { "image": "wallpaper/video_dark.webm", "first_frame": "wallpaper/first_frame.jpg", "text_color": "#992A3F" },
                        "light": { "image": "wallpaper/video_dark.webm", "first_frame": "wallpaper/first_frame.jpg" }
                    }
                }
            }
        })
    }

    #[test]
    fn a_mod_of_the_first_schema_has_one_variant_of_each_part() {
        let manifest = first_schema_manifest();
        let gx_mod = GxMod::from_manifest(manifest.as_object().unwrap()).unwrap().unwrap();
        assert_eq!(gx_mod.schema_version, 1);
        assert_eq!(gx_mod.theme.len(), 1);
        assert_eq!(gx_mod.theme[0].id, "0");
        assert_eq!(gx_mod.theme[0].dark.as_ref().unwrap().accent.unwrap().hue, 266.0);
        assert_eq!(gx_mod.wallpaper.len(), 1);
        assert_eq!(
            gx_mod.wallpaper[0].dark.as_ref().unwrap().image,
            "wallpaper/video_dark.webm"
        );
        assert_eq!(gx_mod.background_music[0].tracks, ["music/track_1.mp3"]);
        assert_eq!(gx_mod.browser_sounds[0].sounds.len(), 2);
        assert_eq!(gx_mod.keyboard_sounds[0].sounds.len(), 2);
        for feature in [
            GxFeature::Theme,
            GxFeature::Wallpaper,
            GxFeature::BackgroundMusic,
            GxFeature::BrowserSounds,
            GxFeature::KeyboardSounds,
            GxFeature::WebModding,
        ] {
            assert_eq!(gx_mod.variants(feature).len(), 1, "{feature:?}");
        }
        let paths: Vec<String> = gx_mod
            .referenced_paths()
            .into_iter()
            .map(|(_, path)| path.to_owned())
            .collect();
        assert!(paths.iter().any(|path| path == "keyboard/letter_2.wav"), "{paths:?}");
        assert!(
            paths.iter().any(|path| path == "wallpaper/first_frame.jpg"),
            "{paths:?}"
        );
    }

    #[test]
    fn page_styles_are_named_by_the_sites_that_they_restyle() {
        let mut manifest = first_schema_manifest();
        manifest["mod"]["payload"]["page_styles"] = json!([
            { "css": ["webmodding/opera.css", "webmodding/script.js"], "matches": ["https://*.opera.com/*", "https://www.opera.com/*"] },
            { "css": ["webmodding/discord.css"], "matches": ["https://*.discord.com/*"] },
            "nonsense"
        ]);
        let gx_mod = GxMod::from_manifest(manifest.as_object().unwrap()).unwrap().unwrap();
        let styles = gx_mod.page_styles();
        assert_eq!(styles.len(), 2);
        assert_eq!(styles[0].css, ["webmodding/opera.css"]);
        assert_eq!(styles[1].id, "1");
        let ids: Vec<String> = gx_mod
            .variants(GxFeature::WebModding)
            .into_iter()
            .map(|variant| variant.id)
            .collect();
        assert_eq!(ids, ["0|opera.com", "1|discord.com"]);
        // NB: A page style shows the mod's largest icon.
        let mut manifest = manifest.clone();
        manifest["icons"] = json!({ "16": "icon_16.png", "512": "/icon_512.png", "1024": "icon.svg.txt" });
        let with_icon = GxMod::from_manifest(manifest.as_object().unwrap()).unwrap().unwrap();
        assert_eq!(
            with_icon.variants(GxFeature::WebModding)[0].preview,
            Preview::Image("icon_512.png".to_owned())
        );
        assert!(with_icon.preview_paths().contains(&"icon_512.png".to_owned()));
        assert_eq!(site_of_match_pattern("<all_urls>").as_deref(), Some(ALL_SITES));
        assert_eq!(site_of_match_pattern("*://*/*").as_deref(), Some(ALL_SITES));
        assert_eq!(
            site_of_match_pattern("http://127.0.0.1:8080/*").as_deref(),
            Some("127.0.0.1")
        );
        assert_eq!(site_of_match_pattern("not a pattern"), None);
        let both = PageStyle {
            id: "0".to_owned(),
            name: None,
            css: vec!["a.css".to_owned()],
            matches: vec!["https://*.opera.com/*".to_owned(), "https://*.discord.com/*".to_owned()],
        };
        assert_eq!(both.for_site("discord.com").matches, ["https://*.discord.com/*"]);
    }

    // NB: Mods of the first schema give their shaders as an object, each under its name, as the store's do.
    #[test]
    fn the_shaders_of_a_mod_of_the_first_schema_are_named_by_their_keys() {
        let manifest = object_of(json!({
            "mod": {
                "schema_version": 1,
                "payload": {
                    "shaders": {
                        "Color Glitch": { "path": "shader/colorglitch.txt", "animation": { "duration": 60, "steps": 3600 } },
                        "Still": { "path": "shader/still.txt" },
                        "Broken animation": { "path": "shader/broken.txt", "animation": { "duration": 0, "steps": 10 } }
                    }
                }
            }
        }));
        let gx_mod = GxMod::from_manifest(&manifest).unwrap().unwrap();
        let names: Vec<&str> = gx_mod.shaders.iter().map(|shader| shader.name.as_str()).collect();
        assert_eq!(names, ["Color Glitch", "Still", "Broken animation"]);
        assert_eq!(gx_mod.shaders[0].id, "Color Glitch");
        assert_eq!(
            gx_mod.shaders[0].animation,
            Some(ShaderAnimation {
                duration: 60.0,
                steps: 3600.0
            })
        );
        assert_eq!(gx_mod.shaders[1].animation, None);
        assert_eq!(gx_mod.shaders[2].animation, None);
        let variants = gx_mod.variants(GxFeature::Shaders);
        assert_eq!(variants.len(), 3);
        assert_eq!(variants[1].name.as_deref(), Some("Still"));

        // One shader that names its file is the only one.
        let manifest = object_of(json!({
            "mod": { "schema_version": 1, "payload": { "shaders": { "path": "shader/only.txt" } } }
        }));
        let gx_mod = GxMod::from_manifest(&manifest).unwrap().unwrap();
        assert_eq!(gx_mod.shaders.len(), 1);
        assert_eq!(gx_mod.shaders[0].id, "0");
        assert_eq!(gx_mod.shaders[0].path, "shader/only.txt");
    }
}
