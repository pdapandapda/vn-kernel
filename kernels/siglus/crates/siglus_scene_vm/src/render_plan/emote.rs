//! E-mote object composition, shared by the renderers: the sprites of an
//! E-mote scene become draws (vertices, texture, native blend mode and the
//! stencil masks that clip them) into the object's render target.

use std::collections::{HashMap, HashSet};
use std::sync::Arc;

use bytemuck::{Pod, Zeroable};
use eluna::{EmoteDrawFrameInfo, EmoteDrawPass, EmoteStaticScene, EmoteStaticSprite};

use crate::emote::EmoteRenderPacket;

#[repr(C)]
#[derive(Debug, Clone, Copy, Pod, Zeroable)]
pub(crate) struct EmoteVertex {
    pub(crate) clip_position: [f32; 2],
    pub(crate) model_position: [f32; 2],
    pub(crate) texcoord: [f32; 2],
    pub(crate) color: [f32; 4],
    pub(crate) blend_mode: f32,
    pub(crate) clip_rect: [f32; 4],
    pub(crate) wipe: [f32; 3],
}

/// Where a draw's texture comes from.
#[derive(Debug, Clone, Copy)]
pub(crate) enum EmoteTexture {
    Resource(u32),
    Feedback,
}

/// One sprite of an E-mote scene.
#[derive(Debug)]
pub(crate) struct EmoteDraw {
    pub(crate) texture: EmoteTexture,
    pub(crate) vertices: Vec<EmoteVertex>,
    /// Native blend mode 0..=5 (see `native_blend_index`).
    pub(crate) blend_index: usize,
    /// Masks drawn into the stencil before the sprite; empty for none.
    pub(crate) stencil_groups: Vec<EmoteStencilGroup>,
    pub(crate) stencil_initial_reference: u32,
    pub(crate) stencil_final_reference: u32,
}

/// Masks of one stencil phase: 1 increments inside, 2 decrements.
#[derive(Debug)]
pub(crate) struct EmoteStencilGroup {
    pub(crate) phase: u32,
    pub(crate) sources: Vec<EmoteStencilSource>,
}

#[derive(Debug)]
pub(crate) struct EmoteStencilSource {
    pub(crate) texture: EmoteTexture,
    pub(crate) vertices: Vec<EmoteVertex>,
}

pub(crate) fn native_blend_index(blend_mode: u32) -> usize {
    match blend_mode & 0xFF0F {
        0..=5 => (blend_mode & 0xFF0F) as usize,
        _ => 0,
    }
}

/// The draws that render `packet` into its object target, in order.
///
/// The planned geometry is cached on the packet because both the GPU
/// compositor and the CPU alpha hit test ask for it on the same frame; the
/// old implementation rebuilt the whole scene twice per frame.
pub(crate) fn plan_emote_draws(packet: &EmoteRenderPacket) -> Arc<Vec<EmoteDraw>> {
    if let Some(draws) = packet.planned_draws.get() {
        return draws.clone();
    }
    let draws = Arc::new(plan_emote_draws_uncached(packet));
    let _ = packet.planned_draws.set(draws.clone());
    draws
}

fn plan_emote_draws_uncached(packet: &EmoteRenderPacket) -> Vec<EmoteDraw> {
    let scene = packet.scene.as_ref();
    let visible: Vec<&EmoteStaticSprite> = scene
        .sprites
        .iter()
        .filter(|sprite| sprite.visible && sprite.opacity > 0.0)
        .collect();
    let mut key_to_sprite = HashMap::<Vec<u64>, &EmoteStaticSprite>::new();
    for sprite in &visible {
        key_to_sprite.insert(sprite.draw_frame_info.native_draw_key.clone(), *sprite);
    }
    let layer_infos: HashMap<Vec<u64>, &EmoteDrawFrameInfo> = scene
        .layer_states
        .iter()
        .map(|state| {
            (
                state.draw_frame_info.native_draw_key.clone(),
                &state.draw_frame_info,
            )
        })
        .collect();

    let mut draws = Vec::new();
    for sprite in visible {
        if matches!(
            sprite.draw_frame_info.pass,
            EmoteDrawPass::MaskGeneration | EmoteDrawPass::StencilCompositeMask
        ) {
            continue;
        }
        if !sprite.feedback_history && !packet.textures.contains_key(&sprite.texture_resource_index)
        {
            continue;
        }
        let (stencil_groups, initial_reference, final_reference) =
            stencil_groups_for_sprite(packet, scene, &key_to_sprite, &layer_infos, sprite);
        let vertices = sprite_vertices(packet, sprite);
        if vertices.is_empty() {
            continue;
        }
        draws.push(EmoteDraw {
            texture: if sprite.feedback_history {
                EmoteTexture::Feedback
            } else {
                EmoteTexture::Resource(sprite.texture_resource_index)
            },
            vertices,
            blend_index: native_blend_index(sprite.blend_mode),
            stencil_groups,
            stencil_initial_reference: initial_reference,
            stencil_final_reference: final_reference,
        });
    }
    draws
}

fn stencil_groups_for_sprite(
    packet: &EmoteRenderPacket,
    scene: &EmoteStaticScene,
    key_to_sprite: &HashMap<Vec<u64>, &EmoteStaticSprite>,
    layer_infos: &HashMap<Vec<u64>, &EmoteDrawFrameInfo>,
    sprite: &EmoteStaticSprite,
) -> (Vec<EmoteStencilGroup>, u32, u32) {
    let mut chain = Vec::<&EmoteDrawFrameInfo>::new();
    let mut cursor = sprite.draw_frame_info.stencil_parent_native_key.as_ref();
    let mut visited = HashSet::<Vec<u64>>::new();
    while let Some(key) = cursor {
        if !visited.insert(key.clone()) {
            break;
        }
        let Some(info) = layer_infos.get(key).copied() else {
            break;
        };
        if matches!(info.stencil_phase, 1 | 2) {
            chain.push(info);
        }
        cursor = info.stencil_parent_native_key.as_ref();
    }
    if chain.is_empty() {
        return (Vec::new(), 0, 0);
    }
    let initial_reference: u32 = if chain.iter().any(|info| info.stencil_phase == 2) {
        1
    } else {
        0
    };
    let mut final_reference = initial_reference;
    let mut groups = Vec::new();
    for phase in [1i64, 2i64] {
        for info in chain
            .iter()
            .copied()
            .filter(|info| info.stencil_phase == phase)
        {
            let source_keys = if (info.stencil_type & 4) != 0 {
                scene
                    .composite_mask_sources_by_key
                    .get(&info.native_draw_key)
                    .cloned()
                    .unwrap_or_default()
            } else {
                vec![info.native_draw_key.clone()]
            };
            let mut sources = Vec::new();
            for key in source_keys {
                let Some(source) = key_to_sprite.get(&key).copied() else {
                    continue;
                };
                if !source.feedback_history
                    && !packet.textures.contains_key(&source.texture_resource_index)
                {
                    continue;
                }
                let vertices = sprite_vertices(packet, source);
                if vertices.is_empty() {
                    continue;
                }
                sources.push(EmoteStencilSource {
                    texture: if source.feedback_history {
                        EmoteTexture::Feedback
                    } else {
                        EmoteTexture::Resource(source.texture_resource_index)
                    },
                    vertices,
                });
            }
            groups.push(EmoteStencilGroup {
                phase: phase as u32,
                sources,
            });
            if phase == 1 {
                final_reference = final_reference.saturating_add(1).min(255);
            }
        }
    }
    (groups, initial_reference, final_reference)
}

fn sprite_vertices(packet: &EmoteRenderPacket, sprite: &EmoteStaticSprite) -> Vec<EmoteVertex> {
    if let Some(mesh) = &sprite.mesh {
        return mesh_sprite_vertices(packet, sprite, mesh);
    }
    let left = sprite.left();
    let right = sprite.right();
    let top = sprite.top();
    let bottom = sprite.bottom();
    let tl = native_corner_color(sprite, sprite.corner_colors[0]);
    let tr = native_corner_color(sprite, sprite.corner_colors[1]);
    let bl = native_corner_color(sprite, sprite.corner_colors[2]);
    let br = native_corner_color(sprite, sprite.corner_colors[3]);
    let make = |position: [f32; 2], texcoord: [f32; 2], color: [f32; 4]| {
        make_vertex(
            packet,
            sprite,
            transform_sprite_point(sprite, position),
            texcoord,
            color,
        )
    };
    vec![
        make([left, top], [sprite.uv_left, sprite.uv_top], tl),
        make([left, bottom], [sprite.uv_left, sprite.uv_bottom], bl),
        make([right, top], [sprite.uv_right, sprite.uv_top], tr),
        make([right, top], [sprite.uv_right, sprite.uv_top], tr),
        make([left, bottom], [sprite.uv_left, sprite.uv_bottom], bl),
        make([right, bottom], [sprite.uv_right, sprite.uv_bottom], br),
    ]
}

fn mesh_sprite_vertices(
    packet: &EmoteRenderPacket,
    sprite: &EmoteStaticSprite,
    mesh: &eluna::EmoteMeshPatch,
) -> Vec<EmoteVertex> {
    let division_x = mesh.division_x.max(1) as usize;
    let division_y = mesh.division_y.max(1) as usize;
    let left = sprite.left();
    let top = sprite.top();
    let corner_colors = [
        native_corner_color(sprite, sprite.corner_colors[0]),
        native_corner_color(sprite, sprite.corner_colors[1]),
        native_corner_color(sprite, sprite.corner_colors[2]),
        native_corner_color(sprite, sprite.corner_colors[3]),
    ];
    let vertex_at = |ix: usize, iy: usize| {
        let u = ix as f32 / division_x as f32;
        let v = iy as f32 / division_y as f32;
        let p = mesh.sample(u, v);
        let position = [left + p[0] * sprite.width, top + p[1] * sprite.height];
        make_vertex(
            packet,
            sprite,
            transform_sprite_point(sprite, position),
            [
                sprite.uv_left + (sprite.uv_right - sprite.uv_left) * u,
                sprite.uv_top + (sprite.uv_bottom - sprite.uv_top) * v,
            ],
            bilerp_color(corner_colors, u, v),
        )
    };
    let mut vertices = Vec::with_capacity(division_x * division_y * 6);
    for y in 0..division_y {
        for x in 0..division_x {
            let tl = vertex_at(x, y);
            let bl = vertex_at(x, y + 1);
            let tr = vertex_at(x + 1, y);
            let br = vertex_at(x + 1, y + 1);
            vertices.extend_from_slice(&[tl, bl, tr, tr, bl, br]);
        }
    }
    vertices
}

fn make_vertex(
    packet: &EmoteRenderPacket,
    sprite: &EmoteStaticSprite,
    model_position: [f32; 2],
    texcoord: [f32; 2],
    color: [f32; 4],
) -> EmoteVertex {
    // Original Siglus D3D9 Emote render target transform:
    // world translation (-rep_x,+rep_y), half-pixel-adjusted orthographic projection.
    let clip_x = 2.0 * (model_position[0] - packet.rep_x - 0.5) / packet.width.max(1) as f32;
    let clip_y = 2.0 * (0.5 - (model_position[1] + packet.rep_y)) / packet.height.max(1) as f32;
    EmoteVertex {
        clip_position: [clip_x, clip_y],
        model_position,
        texcoord,
        color,
        blend_mode: sprite.blend_mode as f32,
        clip_rect: sprite
            .draw_frame_info
            .clip_rect
            .unwrap_or([-1.0e30, -1.0e30, 1.0e30, 1.0e30]),
        wipe: [
            sprite.draw_frame_info.stencil_wipe_scale,
            sprite.draw_frame_info.stencil_wipe_bias,
            if sprite.draw_frame_info.stencil_wipe_enabled {
                1.0
            } else {
                0.0
            },
        ],
    }
}

fn native_corner_color(sprite: &EmoteStaticSprite, packed: u32) -> [f32; 4] {
    let r = ((packed >> 24) & 0xff) as f32 / 255.0;
    let g = ((packed >> 16) & 0xff) as f32 / 255.0;
    let b = ((packed >> 8) & 0xff) as f32 / 255.0;
    let a = (packed & 0xff) as f32 / 255.0;
    [r, g, b, (a * sprite.opacity).clamp(0.0, 1.0)]
}

fn bilerp_color(corners: [[f32; 4]; 4], u: f32, v: f32) -> [f32; 4] {
    let mut out = [0.0; 4];
    for i in 0..4 {
        let top = corners[0][i] + (corners[1][i] - corners[0][i]) * u;
        let bottom = corners[2][i] + (corners[3][i] - corners[2][i]) * u;
        out[i] = top + (bottom - top) * v;
    }
    out
}

fn transform_sprite_point(sprite: &EmoteStaticSprite, point: [f32; 2]) -> [f32; 2] {
    let sx = if sprite.scale_x.is_finite() {
        sprite.scale_x
    } else {
        1.0
    };
    let sy = if sprite.scale_y.is_finite() {
        sprite.scale_y
    } else {
        1.0
    };
    let angle = if sprite.rotation_degrees.is_finite() {
        sprite.rotation_degrees.to_radians()
    } else {
        0.0
    };
    let (sin, cos) = angle.sin_cos();
    let dx = (point[0] - sprite.center_x) * sx;
    let dy = (point[1] - sprite.center_y) * sy;
    let local = [
        sprite.center_x + dx * cos - dy * sin,
        sprite.center_y + dx * sin + dy * cos,
    ];
    let m = sprite.world_transform;
    [
        m[0] * local[0] + m[1] * local[1] + m[4],
        m[2] * local[0] + m[3] * local[1] + m[5],
    ]
}

/// CPU-side point hit test for a composed E-mote object.
///
/// Mirrors the GPU emote shader contract: triangle coverage at the pixel
/// centre, interpolated `clip_rect` / wipe / vertex colour, point-sampled
/// texture alpha, and the stencil increment/decrement mask chain. Feedback
/// draws have no CPU copy of the previous frame and are treated as opaque
/// when their geometry covers the point.
pub(crate) fn emote_hit_test(packet: &EmoteRenderPacket, x: i32, y: i32) -> bool {
    let width = packet.width.max(1);
    let height = packet.height.max(1);
    if x < 0 || y < 0 || x as u32 >= width || y as u32 >= height {
        return false;
    }
    let clip_point = [
        2.0 * (x as f32 + 0.5) / width as f32 - 1.0,
        1.0 - 2.0 * (y as f32 + 0.5) / height as f32,
    ];
    let textures = &packet.textures;
    let draws = plan_emote_draws(packet);
    draws.iter().any(|draw| {
        vertices_may_cover(&draw.vertices, clip_point)
            && stencil_allows(draw, textures, clip_point)
            && coverage_at(&draw.texture, &draw.vertices, textures, clip_point)
    })
}

fn vertices_may_cover(vertices: &[EmoteVertex], point: [f32; 2]) -> bool {
    let mut min_x = f32::INFINITY;
    let mut min_y = f32::INFINITY;
    let mut max_x = f32::NEG_INFINITY;
    let mut max_y = f32::NEG_INFINITY;
    for vertex in vertices {
        let [x, y] = vertex.clip_position;
        min_x = min_x.min(x);
        min_y = min_y.min(y);
        max_x = max_x.max(x);
        max_y = max_y.max(y);
    }
    point[0] >= min_x && point[0] <= max_x && point[1] >= min_y && point[1] <= max_y
}

fn stencil_allows(
    draw: &EmoteDraw,
    textures: &HashMap<u32, crate::emote::EmoteDecodedTexture>,
    clip_point: [f32; 2],
) -> bool {
    if draw.stencil_groups.is_empty() {
        return true;
    }
    let initial = draw.stencil_initial_reference as u8;
    let final_ref = draw.stencil_final_reference as u8;
    let mut stencil = initial;
    let mut reference = initial;
    for group in &draw.stencil_groups {
        if group.phase != 1 {
            continue;
        }
        let group_ref = reference;
        reference = reference.saturating_add(1);
        if stencil == group_ref
            && group
                .sources
                .iter()
                .any(|source| coverage_at(&source.texture, &source.vertices, textures, clip_point))
        {
            stencil = stencil.wrapping_add(1);
        }
    }
    if stencil == final_ref {
        let outside = draw.stencil_groups.iter().any(|group| {
            group.phase == 2
                && group
                    .sources
                    .iter()
                    .any(|source| coverage_at(&source.texture, &source.vertices, textures, clip_point))
        });
        if outside {
            stencil = stencil.wrapping_sub(1);
        }
    }
    stencil == final_ref
}

fn coverage_at(
    texture: &EmoteTexture,
    vertices: &[EmoteVertex],
    textures: &HashMap<u32, crate::emote::EmoteDecodedTexture>,
    clip_point: [f32; 2],
) -> bool {
    for tri in vertices.chunks_exact(3) {
        let [ax, ay] = tri[0].clip_position;
        let [bx, by] = tri[1].clip_position;
        let [cx, cy] = tri[2].clip_position;
        if clip_point[0] < ax.min(bx).min(cx)
            || clip_point[0] > ax.max(bx).max(cx)
            || clip_point[1] < ay.min(by).min(cy)
            || clip_point[1] > ay.max(by).max(cy)
        {
            continue;
        }
        let Some(weights) = barycentric(clip_point, tri[0].clip_position, tri[1].clip_position, tri[2].clip_position) else {
            continue;
        };
        let [w0, w1, w2] = weights;
        let lerp = |a: f32, b: f32, c: f32| w0 * a + w1 * b + w2 * c;
        let model_x = lerp(tri[0].model_position[0], tri[1].model_position[0], tri[2].model_position[0]);
        let model_y = lerp(tri[0].model_position[1], tri[1].model_position[1], tri[2].model_position[1]);
        let clip_left = lerp(tri[0].clip_rect[0], tri[1].clip_rect[0], tri[2].clip_rect[0]);
        let clip_top = lerp(tri[0].clip_rect[1], tri[1].clip_rect[1], tri[2].clip_rect[1]);
        let clip_right = lerp(tri[0].clip_rect[2], tri[1].clip_rect[2], tri[2].clip_rect[2]);
        let clip_bottom = lerp(tri[0].clip_rect[3], tri[1].clip_rect[3], tri[2].clip_rect[3]);
        if model_x < clip_left || model_y < clip_top || model_x > clip_right || model_y > clip_bottom {
            continue;
        }
        let u = lerp(tri[0].texcoord[0], tri[1].texcoord[0], tri[2].texcoord[0]);
        let v = lerp(tri[0].texcoord[1], tri[1].texcoord[1], tri[2].texcoord[1]);
        let color_alpha = lerp(tri[0].color[3], tri[1].color[3], tri[2].color[3]);
        let mut alpha = texture_alpha(texture, textures, u, v) * color_alpha;
        let wipe_z = lerp(tri[0].wipe[2], tri[1].wipe[2], tri[2].wipe[2]);
        if wipe_z > 0.5 {
            let wipe_x = lerp(tri[0].wipe[0], tri[1].wipe[0], tri[2].wipe[0]);
            let wipe_y = lerp(tri[0].wipe[1], tri[1].wipe[1], tri[2].wipe[1]);
            alpha = (alpha * wipe_x + wipe_y).clamp(0.0, 1.0);
        }
        if alpha > 0.003 {
            return true;
        }
    }
    false
}

fn barycentric(point: [f32; 2], a: [f32; 2], b: [f32; 2], c: [f32; 2]) -> Option<[f32; 3]> {
    let v0 = [b[0] - a[0], b[1] - a[1]];
    let v1 = [c[0] - a[0], c[1] - a[1]];
    let v2 = [point[0] - a[0], point[1] - a[1]];
    let denom = v0[0] * v1[1] - v1[0] * v0[1];
    if denom.abs() < 1.0e-12 {
        return None;
    }
    let w1 = (v2[0] * v1[1] - v1[0] * v2[1]) / denom;
    let w2 = (v0[0] * v2[1] - v2[0] * v0[1]) / denom;
    let w0 = 1.0 - w1 - w2;
    // Match the rasterizer's top-left boundary inclusion closely enough for
    // cursor hit testing.
    let eps = -1.0e-5;
    (w0 >= eps && w1 >= eps && w2 >= eps).then_some([w0, w1, w2])
}

fn texture_alpha(
    texture: &EmoteTexture,
    textures: &HashMap<u32, crate::emote::EmoteDecodedTexture>,
    u: f32,
    v: f32,
) -> f32 {
    let EmoteTexture::Resource(index) = texture else {
        // Feedback (previous frame) has no CPU-side texture; let geometry
        // decide so hit testing never blocks on a GPU copy.
        return 1.0;
    };
    let Some(image) = textures.get(index) else {
        return 0.0;
    };
    if image.width == 0 || image.height == 0 {
        return 0.0;
    }
    let texel_x = ((u * image.width as f32).floor() as i64).clamp(0, image.width as i64 - 1) as usize;
    let texel_y = ((v * image.height as f32).floor() as i64).clamp(0, image.height as i64 - 1) as usize;
    let offset = (texel_y * image.width as usize + texel_x) * 4 + 3;
    image.rgba.get(offset).copied().unwrap_or(0) as f32 / 255.0
}

#[cfg(test)]
mod hit_tests {
    use super::*;
    use crate::emote::EmoteDecodedTexture;
    use std::sync::Arc;

    fn vertex(
        clip: [f32; 2],
        model: [f32; 2],
        uv: [f32; 2],
        alpha: f32,
        clip_rect: [f32; 4],
    ) -> EmoteVertex {
        EmoteVertex {
            clip_position: clip,
            model_position: model,
            texcoord: uv,
            color: [1.0, 1.0, 1.0, alpha],
            blend_mode: 0.0,
            clip_rect,
            wipe: [0.0, 0.0, 0.0],
        }
    }

    fn quad(clip_rect: [f32; 4], alpha: f32) -> Vec<EmoteVertex> {
        let uv = |x: f32, y: f32| [x, y];
        let v = |x: f32, y: f32| {
            let p = [x, y];
            vertex(p, p, uv((x + 1.0) * 0.5, (y + 1.0) * 0.5), alpha, clip_rect)
        };
        vec![
            v(-1.0, 1.0),
            v(-1.0, -1.0),
            v(1.0, 1.0),
            v(1.0, 1.0),
            v(-1.0, -1.0),
            v(1.0, -1.0),
        ]
    }

    fn half_quad(left: bool) -> Vec<EmoteVertex> {
        let x0 = if left { -1.0 } else { 0.0 };
        let x1 = if left { 0.0 } else { 1.0 };
        let v = |x: f32, y: f32| {
            let p = [x, y];
            vertex(p, p, [0.25, 0.5], 1.0, [-1e30, -1e30, 1e30, 1e30])
        };
        vec![
            v(x0, 1.0),
            v(x0, -1.0),
            v(x1, 1.0),
            v(x1, 1.0),
            v(x0, -1.0),
            v(x1, -1.0),
        ]
    }

    fn checker_textures() -> HashMap<u32, EmoteDecodedTexture> {
        // Left column opaque, right column transparent.
        let mut rgba = Vec::new();
        for _y in 0..2 {
            rgba.extend_from_slice(&[255, 255, 255, 255]); // x=0
            rgba.extend_from_slice(&[255, 255, 255, 0]); // x=1
        }
        HashMap::from([(
            7,
            EmoteDecodedTexture {
                width: 2,
                height: 2,
                rgba: Arc::new(rgba),
            },
        )])
    }

    #[test]
    fn geometry_respects_texture_alpha_and_color() {
        let textures = checker_textures();
        let quad = quad([-1e30, -1e30, 1e30, 1e30], 1.0);
        assert!(coverage_at(&EmoteTexture::Resource(7), &quad, &textures, [-0.5, 0.0]));
        assert!(!coverage_at(&EmoteTexture::Resource(7), &quad, &textures, [0.5, 0.0]));
        let transparent = quad_alpha([-1e30, -1e30, 1e30, 1e30], 0.0);
        assert!(!coverage_at(&EmoteTexture::Resource(7), &transparent, &textures, [-0.5, 0.0]));
    }

    fn quad_alpha(clip_rect: [f32; 4], alpha: f32) -> Vec<EmoteVertex> {
        quad(clip_rect, alpha)
    }

    #[test]
    fn geometry_respects_clip_rect() {
        let textures = checker_textures();
        let clipped = quad([-0.5, -0.5, 0.5, 0.5], 1.0);
        assert!(coverage_at(&EmoteTexture::Resource(7), &clipped, &textures, [-0.25, 0.0]));
        assert!(!coverage_at(&EmoteTexture::Resource(7), &clipped, &textures, [0.8, 0.0]));
    }

    #[test]
    fn stencil_increment_masks_color() {
        let textures = checker_textures();
        let draw = EmoteDraw {
            texture: EmoteTexture::Resource(7),
            vertices: quad([-1e30, -1e30, 1e30, 1e30], 1.0),
            blend_index: 0,
            stencil_groups: vec![EmoteStencilGroup {
                phase: 1,
                sources: vec![EmoteStencilSource {
                    texture: EmoteTexture::Resource(7),
                    vertices: half_quad(true),
                }],
            }],
            stencil_initial_reference: 0,
            stencil_final_reference: 1,
        };
        assert!(stencil_allows(&draw, &textures, [-0.5, 0.0]));
        assert!(!stencil_allows(&draw, &textures, [0.5, 0.0]));
    }

    #[test]
    fn stencil_phase_two_punches_hole() {
        let textures = checker_textures();
        let draw = EmoteDraw {
            texture: EmoteTexture::Resource(7),
            vertices: quad([-1e30, -1e30, 1e30, 1e30], 1.0),
            blend_index: 0,
            stencil_groups: vec![EmoteStencilGroup {
                phase: 2,
                sources: vec![EmoteStencilSource {
                    texture: EmoteTexture::Resource(7),
                    vertices: half_quad(true),
                }],
            }],
            stencil_initial_reference: 1,
            stencil_final_reference: 1,
        };
        assert!(!stencil_allows(&draw, &textures, [-0.5, 0.0]));
        assert!(stencil_allows(&draw, &textures, [0.5, 0.0]));
    }
}
