//! 启动探测缓存(script key / 补丁编码路线)。
//!
//! 缓存位置: `$XDG_CACHE_HOME/vn-kernel/yuris` 或 `~/.cache/vn-kernel/yuris`。
//! 指纹 = 工程根顶层条目 + 全部 pack 文件的名字/大小/mtime;任一变化即失效。
//! 仅在封包工程(至少有 `base`/`updates` YPF)启用;纯散盘开发工程直接重算,
//! 避免递归扫描/陈旧缓存。缓存读写失败一律静默退回计算路径。

use std::path::PathBuf;

use crate::project::Project;

const VERSION: &str = "yu-startup-cache-v1";

fn cache_root() -> Option<PathBuf> {
    if let Some(dir) = std::env::var_os("XDG_CACHE_HOME") {
        if !dir.is_empty() {
            return Some(PathBuf::from(dir).join("vn-kernel").join("yuris"));
        }
    }
    std::env::var_os("HOME")
        .filter(|home| !home.is_empty())
        .map(|home| PathBuf::from(home).join(".cache").join("vn-kernel").join("yuris"))
}

fn mtime_nanos(meta: &std::fs::Metadata) -> u128 {
    meta.modified()
        .ok()
        .and_then(|time| time.duration_since(std::time::UNIX_EPOCH).ok())
        .map_or(0, |dur| dur.as_nanos())
}

fn game_path(project: &Project) -> PathBuf {
    std::fs::canonicalize(project.root()).unwrap_or_else(|_| project.root().to_path_buf())
}

fn cache_path(project: &Project) -> Option<PathBuf> {
    let root = game_path(project);
    let id = crate::sha::sha256_hex(root.to_string_lossy().as_bytes());
    Some(
        cache_root()?
            .join(format!("startup-{}.cache", &id[..16]))
            .to_path_buf(),
    )
}

/// 工程指纹;`None` = 不启用缓存(散盘工程或目录不可读)。
fn fingerprint(project: &Project) -> Option<String> {
    let packs = project.packs();
    if packs.is_empty() {
        return None;
    }
    let mut text = String::new();
    text.push_str(VERSION);
    text.push('\n');
    text.push_str(&game_path(project).to_string_lossy());
    text.push('\n');
    let root = project.root();
    let mut entries = Vec::new();
    for entry in std::fs::read_dir(root).ok()? {
        let Ok(entry) = entry else { continue };
        let Ok(meta) = entry.metadata() else { continue };
        let kind = if meta.is_dir() { "d" } else { "f" };
        entries.push(format!(
            "root\t{}\t{}\t{}\t{}",
            entry.file_name().to_string_lossy(),
            kind,
            meta.len(),
            mtime_nanos(&meta)
        ));
    }
    entries.sort();
    for entry in entries {
        text.push_str(&entry);
        text.push('\n');
    }
    for pack in packs.base.iter().chain(packs.updates.iter()) {
        let meta = std::fs::metadata(pack).ok()?;
        text.push_str(&format!(
            "pack\t{}\t{}\t{}\n",
            pack.display(),
            meta.len(),
            mtime_nanos(&meta)
        ));
    }
    Some(crate::sha::sha256_hex(text.as_bytes()))
}

/// 读取当前工程指纹下的缓存项;指纹失配/文件缺失返回 `None`。
pub(crate) fn read(project: &Project, key: &str) -> Option<String> {
    let fp = fingerprint(project)?;
    let path = cache_path(project)?;
    let text = std::fs::read_to_string(path).ok()?;
    let (first, rest) = text.split_once('\n')?;
    if first.trim() != fp {
        return None;
    }
    for line in rest.lines() {
        if let Some((entry_key, value)) = line.split_once('\t') {
            if entry_key == key {
                return Some(value.to_string());
            }
        }
    }
    None
}

/// 写入缓存项(与同一指纹下的其它键合并后原子替换)。
pub(crate) fn write(project: &Project, key: &str, value: &str) {
    let Some(fp) = fingerprint(project) else {
        return;
    };
    let Some(path) = cache_path(project) else {
        return;
    };
    if let Some(dir) = path.parent() {
        let _ = std::fs::create_dir_all(dir);
    }
    let mut entries: Vec<(String, String)> = Vec::new();
    if let Ok(text) = std::fs::read_to_string(&path) {
        if let Some((first, rest)) = text.split_once('\n') {
            if first.trim() == fp {
                for line in rest.lines() {
                    if let Some((entry_key, entry_value)) = line.split_once('\t') {
                        if entry_key != key {
                            entries.push((entry_key.to_string(), entry_value.to_string()));
                        }
                    }
                }
            }
        }
    }
    entries.push((key.to_string(), value.replace(['\n', '\r'], " ")));
    let mut out = format!("{fp}\n");
    for (entry_key, entry_value) in entries {
        out.push_str(&format!("{entry_key}\t{entry_value}\n"));
    }
    let tmp = path.with_extension("tmp");
    if std::fs::write(&tmp, out).is_ok() {
        let _ = std::fs::rename(&tmp, &path);
    }
}
