// SPDX-License-Identifier: AGPL-3.0-only
// プレビューの縮小画像（video_preview の JPEG の Base64）を、Canvas に描ける画像にする。
// 描く処理は Canvas の 2D コンテキストと createImageBitmap を使うので、使えない環境（テストの jsdom）では
// 描かずに捨てる。プレビューは確認用で、描けなくても番組の映像には影響しない。

/**
 * Base64 の JPEG をバイト列にする。
 * @param base64 video_preview の jpeg
 * @returns バイト列。Base64 として読めなければ undefined
 */
export function decodePreviewJpeg(base64: string): Uint8Array<ArrayBuffer> | undefined {
  let binary: string;
  try {
    binary = atob(base64);
  } catch {
    return undefined;
  }
  const bytes = new Uint8Array(binary.length);
  for (let i = 0; i < binary.length; i += 1) bytes[i] = binary.charCodeAt(i);
  return bytes;
}

/**
 * JPEG のバイト列を Canvas に描ける画像にする。
 * @param bytes JPEG のバイト列
 * @returns 画像。この環境で画像を作れないか、壊れた JPEG なら undefined
 */
export async function toPreviewBitmap(
  bytes: Uint8Array<ArrayBuffer>,
): Promise<ImageBitmap | undefined> {
  if (typeof createImageBitmap !== "function") return undefined;
  try {
    return await createImageBitmap(new Blob([bytes], { type: "image/jpeg" }));
  } catch {
    return undefined;
  }
}
