// SPDX-License-Identifier: AGPL-3.0-only
// プレビューの縮小画像の Base64 を読む。読めない値は描かずに捨てる。
import { describe, expect, it } from "vitest";
import { decodePreviewJpeg } from "./preview-image";

describe("decodePreviewJpeg", () => {
  it("Base64 をバイト列にする", () => {
    // JPEG の先頭の印（SOI と APP0 の始まり）。
    expect(Array.from(decodePreviewJpeg("/9j/4A==") ?? [])).toEqual([0xff, 0xd8, 0xff, 0xe0]);
  });

  it("Base64 として読めなければ undefined", () => {
    expect(decodePreviewJpeg("***")).toBeUndefined();
  });
});
