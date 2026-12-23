# Terrain review for terrain24d

With all 13 real STX textures bound and no fallback active, terrain24d still shows tall purple walls, water sheets outside the main area, and dim terrain. Visibility, geometry, layering, and lighting remain unresolved in the capture tool and specs, so none of these defects can yet be tied to one cause.

## Visibility and geometry

The capture tool leaves face filtering unset, draws all section 23 triangles, and disables backface culling. Its camera fits all referenced vertices inside near and far planes. Each triangle stores an unassigned leading byte and face code, while type 7 and 10 records and extra vertex floats remain unmapped. The walls and outer water sheets could be stored boundary or water meshes, faces skipped by face code or leading byte, or back sides hidden by culling.

## Layering

Layer 0 batches draw opaque with depth writes on and ignore layer 0 corner alpha, while higher layers blend with depth writes off. All batches use wrap addressing and linear filtering, grouped by layer and material. Each hunt map has 185,553 corners with alpha below 255 and 316,389 corners outside 0 to 1 coordinates. Original D3D7 addressing, alpha test, blend rules, and draw order remain unverified, so layer 0 cannot blend or drop masked pixels.

## Lighting

The capture tool replaces stored corner colors with synthetic sunlight weights that stay below full brightness on flat ground and fall near a quarter on shaded walls. Original D3D7 lights, materials, stored color byte order, and extra vertex floats remain unverified.

## Next verification

- Tabulate face codes, leading bytes, texture slots, heights, and bounds in cretaceous24.zon to inspect actual mesh contents.
- Render masks by face code, leading byte, culling mode, and camera clip planes to separate clipping from stored meshes.
- Render layer 0 alone, higher layers alone, clamp versus wrap addressing, and layer 0 alpha test to check layer semantics.
- Compare unlit white, raw stored RGB and BGR corner colors, and synthetic shading against D3D7 light and material traces.
