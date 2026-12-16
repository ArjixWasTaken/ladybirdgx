/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Which variant of each feature of GX mods the user picked, from which installed mod, and the presets of such picks
//! that the user saved, in a file of the profile. See gx_mod.rs for the features.
//!
//! A pick names a mod and a variant of it. What is active is worked out from the picks and the mods that are installed
//! and enabled as it is read, and never written back, so that a mod that is disabled for a while, or updated, gets its
//! picks back.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

use serde_json::{Map, Value, json};

use super::gx_mod::{self, GxCategory, GxFeature, VariantInfo};
use super::profile_files::{self, MissingDirectory};
use super::ui_text::sanitize_ui_text;

/// The most presets that the user may save.
pub const MAX_PRESETS: usize = 6;
/// The longest name of a preset, in characters.
pub const MAX_PRESET_NAME_LENGTH: usize = 40;
/// The ID of the preset that the browser has, which turns every feature off.
pub const DEFAULT_PRESET_ID: &str = "default";

/// A variant of a feature of an installed mod.
#[derive(Clone, Debug, Eq, PartialEq)]
pub struct VariantRef {
    pub mod_id: String,
    pub variant_id: String,
}

/// What the user picked for a feature. A feature that is turned off keeps its pick, for when it is turned on again.
#[derive(Clone, Debug, Eq, PartialEq)]
pub struct FeatureChoice {
    pub enabled: bool,
    pub source: Option<VariantRef>,
}

pub type Choices = BTreeMap<GxFeature, FeatureChoice>;

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Preset {
    pub id: String,
    pub name: String,
    pub choices: Choices,
}

#[derive(Clone, Debug, Default, Eq, PartialEq)]
struct Stored {
    choices: Choices,
    presets: Vec<Preset>,
    // How loud each sound feature plays, in percent. Presets do not change it.
    volumes: BTreeMap<GxFeature, u8>,
    // The page style that the user picked for each site, which may be the browser's own. Presets do not change them.
    site_styles: BTreeMap<String, VariantRef>,
}

/// The most sites whose page style the user picked that are kept.
const MAX_SITE_STYLES: usize = 512;

fn variant_ref_from_json(value: &Value) -> Option<VariantRef> {
    Some(VariantRef {
        mod_id: value.get("mod")?.as_str()?.to_owned(),
        variant_id: value.get("variant")?.as_str()?.to_owned(),
    })
}

fn choices_to_json(choices: &Choices) -> Value {
    let mut object = Map::new();
    for (feature, choice) in choices {
        let mut entry = Map::new();
        entry.insert("enabled".to_owned(), json!(choice.enabled));
        if let Some(source) = &choice.source {
            entry.insert("mod".to_owned(), json!(source.mod_id));
            entry.insert("variant".to_owned(), json!(source.variant_id));
        }
        object.insert(feature.key().to_owned(), Value::Object(entry));
    }
    Value::Object(object)
}

// NB: What cannot be read is left out, as no more than some picks are lost.
fn choices_from_json(value: Option<&Value>) -> Choices {
    let mut choices = Choices::new();
    let Some(object) = value.and_then(Value::as_object) else {
        return choices;
    };
    for (key, entry) in object {
        let Some(feature) = GxFeature::from_key(key) else {
            continue;
        };
        let text = |name: &str| entry.get(name).and_then(Value::as_str).map(str::to_owned);
        let source = match (text("mod"), text("variant")) {
            (Some(mod_id), Some(variant_id)) => Some(VariantRef { mod_id, variant_id }),
            _ => None,
        };
        choices.insert(
            feature,
            FeatureChoice {
                enabled: entry.get("enabled").and_then(Value::as_bool).unwrap_or(false),
                source,
            },
        );
    }
    choices
}

impl Stored {
    fn read(path: &Path) -> Self {
        let Ok(text) = std::fs::read_to_string(path) else {
            return Self::default();
        };
        let Ok(value) = serde_json::from_str::<Value>(&text) else {
            return Self::default();
        };
        let presets = value
            .get("presets")
            .and_then(Value::as_array)
            .map(|presets| {
                presets
                    .iter()
                    .filter_map(|preset| {
                        let id = preset.get("id")?.as_str()?.to_owned();
                        let name = preset.get("name")?.as_str()?;
                        (id != DEFAULT_PRESET_ID).then(|| Preset {
                            id,
                            name: sanitize_ui_text(name, MAX_PRESET_NAME_LENGTH),
                            choices: choices_from_json(preset.get("features")),
                        })
                    })
                    .take(MAX_PRESETS)
                    .collect()
            })
            .unwrap_or_default();
        let volumes = value
            .get("volumes")
            .and_then(Value::as_object)
            .map(|volumes| {
                volumes
                    .iter()
                    .filter_map(|(key, volume)| {
                        let feature =
                            GxFeature::from_key(key).filter(|feature| feature.category() == GxCategory::Sounds)?;
                        let volume = volume.as_u64()?.min(100);
                        Some((feature, volume as u8))
                    })
                    .collect()
            })
            .unwrap_or_default();
        let site_styles = value
            .get("site_styles")
            .and_then(Value::as_object)
            .map(|sites| {
                sites
                    .iter()
                    .filter_map(|(site, pick)| Some((site.clone(), variant_ref_from_json(pick)?)))
                    .take(MAX_SITE_STYLES)
                    .collect()
            })
            .unwrap_or_default();
        Self {
            choices: choices_from_json(value.get("features")),
            presets,
            volumes,
            site_styles,
        }
    }

    fn to_json(&self) -> Value {
        let presets: Vec<Value> = self
            .presets
            .iter()
            .map(|preset| json!({ "id": preset.id, "name": preset.name, "features": choices_to_json(&preset.choices) }))
            .collect();
        let volumes: Map<String, Value> = self
            .volumes
            .iter()
            .map(|(feature, volume)| (feature.key().to_owned(), json!(volume)))
            .collect();
        let site_styles: Map<String, Value> = self
            .site_styles
            .iter()
            .map(|(site, pick)| (site.clone(), json!({ "mod": pick.mod_id, "variant": pick.variant_id })))
            .collect();
        json!({
            "version": 1,
            "features": choices_to_json(&self.choices),
            "presets": presets,
            "volumes": volumes,
            "site_styles": site_styles,
        })
    }
}

/// The picks of the profile.
#[derive(Debug, Default)]
pub struct GxModSelection {
    // The file that keeps the picks, or none to keep them in memory only.
    path: Option<PathBuf>,
    stored: Stored,
}

impl GxModSelection {
    /// Reads the picks from the file at the path. A file that is missing or cannot be read holds none.
    pub fn load(path: Option<&Path>) -> Self {
        Self {
            path: path.map(Path::to_path_buf),
            stored: path.map(Stored::read).unwrap_or_default(),
        }
    }

    pub fn choices(&self) -> &Choices {
        &self.stored.choices
    }

    pub fn presets(&self) -> &[Preset] {
        &self.stored.presets
    }

    pub fn site_styles(&self) -> &BTreeMap<String, VariantRef> {
        &self.stored.site_styles
    }

    /// Picks the page style of the site, which may be the browser's own.
    pub fn set_site_style(&mut self, site: &str, pick: VariantRef) -> Result<(), String> {
        self.change(|stored| {
            if stored.site_styles.get(site) == Some(&pick) {
                return Ok(((), false));
            }
            if !stored.site_styles.contains_key(site) && stored.site_styles.len() >= MAX_SITE_STYLES {
                return Err("Too many sites have a page style".to_owned());
            }
            stored.site_styles.insert(site.to_owned(), pick);
            Ok(((), true))
        })
    }

    // Changes the picks as the file holds them right then, under a lock that other browsers of the profile take too, so
    // that none drops what another changed. The change says whether it changed anything, as one that does not writes
    // nothing.
    fn change<T>(&mut self, change: impl FnOnce(&mut Stored) -> Result<(T, bool), String>) -> Result<T, String> {
        let Some(path) = self.path.clone() else {
            let (result, _) = change(&mut self.stored)?;
            return Ok(result);
        };
        // NB: The lock is released when it is dropped, as when this returns.
        let _lock = profile_files::lock(&path.with_extension("json.lock"), MissingDirectory::Create)?;
        let mut stored = Stored::read(&path);
        let (result, changed) = change(&mut stored)?;
        if changed {
            let text = serde_json::to_string_pretty(&stored.to_json()).map_err(|error| error.to_string())?;
            profile_files::replace(&path, text.as_bytes(), MissingDirectory::Create)
                .map_err(|error| format!("Could not write {}: {error}", path.display()))?;
        }
        // NB: The change is kept only once it is written, so that what shows is what the next start reads.
        self.stored = stored;
        Ok(result)
    }

    /// How loud the sound feature plays, from 0 to 1: as the user set it, or fully.
    pub fn volume(&self, feature: GxFeature) -> f64 {
        self.stored
            .volumes
            .get(&feature)
            .map_or(1.0, |volume| f64::from(*volume) / 100.0)
    }

    /// Sets how loud the sound feature plays, from 0 to 1, kept in whole percent.
    pub fn set_volume(&mut self, feature: GxFeature, volume: f64) -> Result<(), String> {
        if feature.category() != GxCategory::Sounds {
            return Err("Only sounds have a volume".to_owned());
        }
        if !volume.is_finite() {
            return Err("The volume must be a number".to_owned());
        }
        let percent = (volume.clamp(0.0, 1.0) * 100.0).round() as u8;
        self.change(|stored| {
            let changed = stored.volumes.get(&feature) != Some(&percent);
            stored.volumes.insert(feature, percent);
            Ok(((), changed))
        })
    }

    /// Turns the feature on or off, with the variant, if one is given, as its pick.
    pub fn set_feature(&mut self, feature: GxFeature, enabled: bool, source: Option<VariantRef>) -> Result<(), String> {
        self.change(|stored| {
            let previous = stored.choices.get(&feature).cloned();
            let source = source.or_else(|| previous.as_ref().and_then(|choice| choice.source.clone()));
            let choice = FeatureChoice { enabled, source };
            let changed = previous.as_ref() != Some(&choice);
            stored.choices.insert(feature, choice);
            Ok(((), changed))
        })
    }

    /// Forgets the picks of a mod that was removed, so that a mod that is installed later can be picked instead. Presets
    /// keep them, as a preset is what the user saved.
    pub fn forget_mod(&mut self, mod_id: &str) -> Result<(), String> {
        self.change(|stored| {
            let before = (stored.choices.len(), stored.site_styles.len());
            stored
                .choices
                .retain(|_, choice| choice.source.as_ref().is_none_or(|source| source.mod_id != mod_id));
            stored.site_styles.retain(|_, pick| pick.mod_id != mod_id);
            Ok(((), (stored.choices.len(), stored.site_styles.len()) != before))
        })
    }

    /// Saves the picks as a preset with the name. Returns its ID.
    pub fn save_preset(&mut self, name: &str) -> Result<String, String> {
        let name = sanitize_ui_text(name.trim(), MAX_PRESET_NAME_LENGTH);
        self.change(|stored| {
            if stored.presets.len() >= MAX_PRESETS {
                return Err(format!("At most {MAX_PRESETS} presets can be saved"));
            }
            let id = stored
                .presets
                .iter()
                .filter_map(|preset| preset.id.parse::<u64>().ok())
                .max()
                .unwrap_or(0)
                + 1;
            let id = id.to_string();
            let name = if name.is_empty() { format!("Preset {id}") } else { name };
            stored.presets.push(Preset {
                id: id.clone(),
                name,
                choices: stored.choices.clone(),
            });
            Ok((id, true))
        })
    }

    /// Makes the picks of the preset with the ID the user's picks. The default preset turns every feature off.
    pub fn apply_preset(&mut self, id: &str) -> Result<(), String> {
        self.change(|stored| {
            let choices = if id == DEFAULT_PRESET_ID {
                // NB: Each feature keeps its pick, for when it is turned on again.
                stored
                    .choices
                    .iter()
                    .map(|(feature, choice)| {
                        (
                            *feature,
                            FeatureChoice {
                                enabled: false,
                                source: choice.source.clone(),
                            },
                        )
                    })
                    .collect()
            } else {
                stored
                    .presets
                    .iter()
                    .find(|preset| preset.id == id)
                    .ok_or_else(|| "No such preset".to_owned())?
                    .choices
                    .clone()
            };
            let changed = choices != stored.choices;
            stored.choices = choices;
            Ok(((), changed))
        })
    }

    pub fn remove_preset(&mut self, id: &str) -> Result<(), String> {
        self.change(|stored| {
            let before = stored.presets.len();
            stored.presets.retain(|preset| preset.id != id);
            Ok(((), stored.presets.len() != before))
        })
    }
}

/// An installed mod that is enabled, and the variants of each feature that it provides.
#[derive(Clone, Debug)]
pub struct CatalogMod {
    pub id: String,
    pub name: String,
    pub variants: BTreeMap<GxFeature, Vec<VariantInfo>>,
}

impl CatalogMod {
    fn variants_of(&self, feature: GxFeature) -> &[VariantInfo] {
        self.variants.get(&feature).map_or(&[], Vec::as_slice)
    }
}

/// The source of the browser's own look and sound of a feature, which the user can pick in place of a mod's, as GX
/// offers its built-in wallpapers, themes and sounds: the wallpaper, theme and sounds of Ladybird, which are none, and
/// pages as their sites style them. No ID of a mod can be it, as those of packages are made of the letters a to p.
pub const BUILT_IN_MOD_ID: &str = "ladybird";
pub const BUILT_IN_VARIANT_ID: &str = "default";

impl VariantRef {
    pub fn built_in() -> Self {
        Self {
            mod_id: BUILT_IN_MOD_ID.to_owned(),
            variant_id: BUILT_IN_VARIANT_ID.to_owned(),
        }
    }

    pub fn is_built_in(&self) -> bool {
        self.mod_id == BUILT_IN_MOD_ID
    }
}

/// Whether the user picked the browser's own look or sound of the feature, which keeps it on with no mod applied.
pub fn is_built_in(choice: Option<&FeatureChoice>) -> bool {
    choice.is_some_and(|choice| choice.enabled && choice.source.as_ref().is_some_and(VariantRef::is_built_in))
}

/// The variant of the feature that is active, given the user's pick and the mods that are installed and enabled, in
/// the order of the list of installed extensions:
/// - none if the feature is off, or was never turned on, or its mod is not in the catalog, as when it is disabled,
///   or if the browser's own was picked;
/// - the variant that was picked, or the first of its mod if the mod no longer has it, as after an update;
/// - the first of all mods, if the feature is on without a pick.
pub fn resolve(choice: Option<&FeatureChoice>, feature: GxFeature, catalog: &[CatalogMod]) -> Option<VariantRef> {
    let choice = choice.filter(|choice| choice.enabled)?;
    if choice.source.as_ref().is_some_and(VariantRef::is_built_in) {
        return None;
    }
    let variant_ref = |catalog_mod: &CatalogMod, variant: &VariantInfo| VariantRef {
        mod_id: catalog_mod.id.clone(),
        variant_id: variant.id.clone(),
    };
    match &choice.source {
        Some(source) => {
            let catalog_mod = catalog.iter().find(|catalog_mod| catalog_mod.id == source.mod_id)?;
            let variants = catalog_mod.variants_of(feature);
            let variant = variants
                .iter()
                .find(|variant| variant.id == source.variant_id)
                .or(variants.first())?;
            Some(variant_ref(catalog_mod, variant))
        }
        None => catalog.iter().find_map(|catalog_mod| {
            catalog_mod
                .variants_of(feature)
                .first()
                .map(|variant| variant_ref(catalog_mod, variant))
        }),
    }
}

/// The sites that the page styles of the mods restyle, in the order of the mods and of their styles, each with the
/// mods' variants for it.
pub fn sites_of_page_styles(catalog: &[CatalogMod]) -> Vec<(String, Vec<(&CatalogMod, &VariantInfo)>)> {
    let mut sites: Vec<(String, Vec<(&CatalogMod, &VariantInfo)>)> = Vec::new();
    for catalog_mod in catalog {
        for variant in catalog_mod.variants_of(GxFeature::WebModding) {
            let Some((_, site)) = gx_mod::split_site_variant_id(&variant.id) else {
                continue;
            };
            let index = match sites.iter().position(|(known, _)| known == site) {
                Some(index) => index,
                None => {
                    sites.push((site.to_owned(), Vec::new()));
                    sites.len() - 1
                }
            };
            // NB: A mod offers one style for each site, its first that restyles it.
            if !sites[index].1.iter().any(|(known, _)| known.id == catalog_mod.id) {
                sites[index].1.push((catalog_mod, variant));
            }
        }
    }
    sites
}

/// The page style that the user picked for the site: that of a mod, which is the mod's variant for the site, as the
/// picked one may be gone after an update, or the browser's own, as it is until the user picks one, or while the
/// picked mod is disabled or no longer restyles the site.
pub fn site_style_pick(
    site: &str,
    options: &[(&CatalogMod, &VariantInfo)],
    site_styles: &BTreeMap<String, VariantRef>,
) -> Option<VariantRef> {
    let variant_ref = |(catalog_mod, variant): &(&CatalogMod, &VariantInfo)| VariantRef {
        mod_id: catalog_mod.id.clone(),
        variant_id: variant.id.clone(),
    };
    match site_styles.get(site) {
        Some(pick) if pick.is_built_in() => Some(VariantRef::built_in()),
        Some(pick) => Some(
            options
                .iter()
                .find(|(catalog_mod, _)| catalog_mod.id == pick.mod_id)
                .map_or_else(VariantRef::built_in, variant_ref),
        ),
        // NB: A site that the user never picked a style for keeps its own, so that a mod that is installed restyles
        //     nothing until the user picks it.
        None => Some(VariantRef::built_in()),
    }
}

/// The page styles that apply, for each site whose pick is a mod's, while web modding is on.
pub fn active_site_styles(
    choices: &Choices,
    site_styles: &BTreeMap<String, VariantRef>,
    catalog: &[CatalogMod],
) -> Vec<VariantRef> {
    if !choices.get(&GxFeature::WebModding).is_some_and(|choice| choice.enabled) {
        return Vec::new();
    }
    sites_of_page_styles(catalog)
        .iter()
        .filter_map(|(site, options)| site_style_pick(site, options, site_styles))
        .filter(|pick| !pick.is_built_in())
        .collect()
}

/// The share of the features of each category that are active, and of all features, in percent.
pub fn percentages(
    choices: &Choices,
    site_styles: &BTreeMap<String, VariantRef>,
    catalog: &[CatalogMod],
) -> (u8, BTreeMap<GxCategory, u8>) {
    let percent = |active: usize, total: usize| (active * 100 + total / 2).checked_div(total).unwrap_or(0) as u8;
    let is_active = |feature: GxFeature| {
        if feature == GxFeature::WebModding {
            return !active_site_styles(choices, site_styles, catalog).is_empty();
        }
        resolve(choices.get(&feature), feature, catalog).is_some()
    };
    let mut categories = BTreeMap::new();
    for category in GxCategory::ALL {
        let features: Vec<GxFeature> = GxFeature::ALL
            .into_iter()
            .filter(|feature| feature.category() == category)
            .collect();
        let active = features.iter().filter(|feature| is_active(**feature)).count();
        categories.insert(category, percent(active, features.len()));
    }
    let active = GxFeature::ALL.into_iter().filter(|feature| is_active(*feature)).count();
    (percent(active, GxFeature::ALL.len()), categories)
}

#[cfg(test)]
mod tests {
    use super::super::gx_mod::Preview;
    use super::super::resource_path::tests::TemporaryDirectory;
    use super::*;

    fn variant(id: &str) -> VariantInfo {
        VariantInfo {
            id: id.to_owned(),
            name: None,
            preview: Preview::None,
        }
    }

    fn catalog_mod(id: &str, features: &[(GxFeature, &[&str])]) -> CatalogMod {
        CatalogMod {
            id: id.to_owned(),
            name: id.to_owned(),
            variants: features
                .iter()
                .map(|(feature, ids)| (*feature, ids.iter().map(|id| variant(id)).collect()))
                .collect(),
        }
    }

    fn source(mod_id: &str, variant_id: &str) -> Option<VariantRef> {
        Some(VariantRef {
            mod_id: mod_id.to_owned(),
            variant_id: variant_id.to_owned(),
        })
    }

    fn choice(enabled: bool, source: Option<VariantRef>) -> FeatureChoice {
        FeatureChoice { enabled, source }
    }

    #[test]
    fn the_active_variant_follows_the_pick_and_the_installed_mods() {
        use GxFeature::*;
        let catalog = [
            catalog_mod("a@crx", &[(Wallpaper, &["0", "1"])]),
            catalog_mod("b@crx", &[(Wallpaper, &["x"]), (Cursors, &["c"])]),
        ];
        assert_eq!(resolve(None, Wallpaper, &catalog), None);
        assert_eq!(
            resolve(Some(&choice(false, source("b@crx", "x"))), Wallpaper, &catalog),
            None
        );
        assert_eq!(
            resolve(Some(&choice(true, source("a@crx", "1"))), Wallpaper, &catalog),
            source("a@crx", "1")
        );
        // NB: A variant that an update took away falls back to the first of its mod.
        assert_eq!(
            resolve(Some(&choice(true, source("a@crx", "gone"))), Wallpaper, &catalog),
            source("a@crx", "0")
        );
        // NB: A mod that is disabled or removed is not in the catalog.
        assert_eq!(
            resolve(Some(&choice(true, source("c@crx", "0"))), Wallpaper, &catalog),
            None
        );
        assert_eq!(
            resolve(Some(&choice(true, source("a@crx", "0"))), Cursors, &catalog),
            None
        );
        assert_eq!(
            resolve(Some(&choice(true, None)), Cursors, &catalog),
            source("b@crx", "c")
        );
        assert_eq!(resolve(Some(&choice(true, None)), Theme, &catalog), None);
    }

    #[test]
    fn percentages_count_the_active_features() {
        use GxFeature::*;
        let catalog = [catalog_mod(
            "a@crx",
            &[(BackgroundMusic, &["0"]), (BrowserSounds, &["0"]), (Wallpaper, &["0"])],
        )];
        let mut choices = Choices::new();
        assert_eq!(percentages(&choices, &BTreeMap::new(), &catalog).0, 0);
        choices.insert(BackgroundMusic, choice(true, source("a@crx", "0")));
        choices.insert(BrowserSounds, choice(true, None));
        choices.insert(KeyboardSounds, choice(true, None));
        choices.insert(Wallpaper, choice(false, source("a@crx", "0")));
        let (overall, categories) = percentages(&choices, &BTreeMap::new(), &catalog);
        assert_eq!(categories[&GxCategory::Sounds], 67);
        assert_eq!(categories[&GxCategory::Interface], 0);
        assert_eq!(categories[&GxCategory::Effects], 0);
        assert_eq!(overall, 15);
    }

    #[test]
    fn picks_are_kept_and_read_again() {
        let directory = TemporaryDirectory::new("gx-mod-selection");
        let path = directory.path.join("gx_mods.json");
        let mut selection = GxModSelection::load(Some(&path));
        selection
            .set_feature(GxFeature::Wallpaper, true, source("a@crx", "0"))
            .unwrap();
        // NB: Turning a feature off keeps its pick.
        selection.set_feature(GxFeature::Wallpaper, false, None).unwrap();
        let selection = GxModSelection::load(Some(&path));
        assert_eq!(
            selection.choices()[&GxFeature::Wallpaper],
            choice(false, source("a@crx", "0"))
        );
    }

    #[test]
    fn volumes_of_sounds_are_kept_apart_from_presets() {
        let directory = TemporaryDirectory::new("gx-mod-selection");
        let path = directory.path.join("gx_mods.json");
        let mut selection = GxModSelection::load(Some(&path));
        assert_eq!(selection.volume(GxFeature::BackgroundMusic), 1.0);
        selection.set_volume(GxFeature::BackgroundMusic, 0.254).unwrap();
        selection.set_volume(GxFeature::KeyboardSounds, 7.0).unwrap();
        assert!(selection.set_volume(GxFeature::Wallpaper, 0.5).is_err());
        assert!(selection.set_volume(GxFeature::BrowserSounds, f64::NAN).is_err());
        selection.save_preset("Quiet").unwrap();
        selection.set_volume(GxFeature::BackgroundMusic, 0.5).unwrap();
        let id = selection.presets()[0].id.clone();
        selection.apply_preset(&id).unwrap();

        let selection = GxModSelection::load(Some(&path));
        assert_eq!(selection.volume(GxFeature::BackgroundMusic), 0.5);
        assert_eq!(selection.volume(GxFeature::KeyboardSounds), 1.0);
        assert_eq!(selection.volume(GxFeature::BrowserSounds), 1.0);
    }

    #[test]
    fn a_change_that_changes_nothing_writes_nothing() {
        let directory = TemporaryDirectory::new("gx-mod-selection");
        let path = directory.path.join("gx_mods.json");
        let mut selection = GxModSelection::load(Some(&path));
        selection.forget_mod("a@crx").unwrap();
        assert!(!path.exists());
    }

    #[test]
    fn a_removed_mod_is_forgotten() {
        let mut selection = GxModSelection::load(None);
        selection
            .set_feature(GxFeature::Cursors, true, source("a@crx", "dark"))
            .unwrap();
        selection
            .set_site_style("opera.com", source("a@crx", "0|opera.com").unwrap())
            .unwrap();
        selection.set_site_style("discord.com", VariantRef::built_in()).unwrap();
        selection
            .set_feature(GxFeature::Theme, true, source("b@crx", "0"))
            .unwrap();
        assert_eq!(
            selection.choices()[&GxFeature::Cursors],
            choice(true, source("a@crx", "dark"))
        );
        selection.forget_mod("a@crx").unwrap();
        assert_eq!(selection.choices().keys().collect::<Vec<_>>(), [&GxFeature::Theme]);
        assert_eq!(selection.site_styles().keys().collect::<Vec<_>>(), ["discord.com"]);
    }

    #[test]
    fn presets_save_apply_and_remove_picks() {
        let directory = TemporaryDirectory::new("gx-mod-selection");
        let path = directory.path.join("gx_mods.json");
        let mut selection = GxModSelection::load(Some(&path));
        selection
            .set_feature(GxFeature::Wallpaper, true, source("a@crx", "0"))
            .unwrap();
        let id = selection.save_preset("  Night\u{0}  ").unwrap();
        assert_eq!(selection.presets()[0].name, "Night");
        assert_eq!(selection.save_preset("").unwrap(), "2");
        assert_eq!(selection.presets()[1].name, "Preset 2");

        selection.apply_preset(DEFAULT_PRESET_ID).unwrap();
        assert_eq!(
            selection.choices()[&GxFeature::Wallpaper],
            choice(false, source("a@crx", "0"))
        );
        selection.apply_preset(&id).unwrap();
        assert!(selection.choices()[&GxFeature::Wallpaper].enabled);
        assert!(selection.apply_preset("nope").is_err());

        selection.remove_preset(&id).unwrap();
        let selection = GxModSelection::load(Some(&path));
        assert_eq!(selection.presets().len(), 1);
        let mut selection = selection;
        for _ in 1..MAX_PRESETS {
            selection.save_preset("x").unwrap();
        }
        assert!(selection.save_preset("one too many").is_err());
    }

    #[test]
    fn changes_of_other_browsers_are_kept() {
        let directory = TemporaryDirectory::new("gx-mod-selection");
        let path = directory.path.join("gx_mods.json");
        let mut first = GxModSelection::load(Some(&path));
        let mut second = GxModSelection::load(Some(&path));
        first.set_feature(GxFeature::Wallpaper, true, None).unwrap();
        second.set_feature(GxFeature::Cursors, true, None).unwrap();
        let selection = GxModSelection::load(Some(&path));
        assert!(selection.choices()[&GxFeature::Wallpaper].enabled);
        assert!(selection.choices()[&GxFeature::Cursors].enabled);
    }

    #[test]
    fn a_file_that_cannot_be_read_holds_nothing() {
        let directory = TemporaryDirectory::new("gx-mod-selection");
        let path = directory.path.join("gx_mods.json");
        std::fs::write(&path, "not json").unwrap();
        assert!(GxModSelection::load(Some(&path)).choices().is_empty());
        std::fs::write(
            &path,
            r#"{ "features": { "game_strips": { "enabled": true }, "theme": { "enabled": "yes" } },
                 "presets": [{ "id": "default", "name": "x" }, { "id": "3" }] }"#,
        )
        .unwrap();
        let selection = GxModSelection::load(Some(&path));
        assert_eq!(selection.choices().len(), 1);
        assert!(!selection.choices()[&GxFeature::Theme].enabled);
        assert!(selection.presets().is_empty());
    }
}
