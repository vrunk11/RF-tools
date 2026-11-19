# The `.rfx` archive format, version 1

An `.rfx` file holds several captures ("tracks") of the same LaserDisc RF
signal, losslessly. A track is stored as the error of a predictor that sees the
track's own past and the samples of the tracks stored before it, so that the
disc's own noise, which every capture shares, is paid for once. Unpacking gives
back the original files bit for bit.

This document is enough to write a reader or a writer. Where the reference
implementation (`crates/rfx`) and this text disagree, the implementation is
right and the text has a bug. The format is at version 1 while it is under
development: nothing in version 1 is frozen yet.

There are two variants of the file. The **predictor variant** (sections 1-8) is
what `rfx pack` writes. The **FLAC variant** (section 9, `rfx pack --flac`) is
an ordinary Matroska audio file. A reader tells them apart by the EBML
DocType: `rfx` or `matroska`.

Conventions: integers in EBML elements are big endian, as EBML defines; the
varints of section 7 are LEB128 (7 bits per byte, low group first, high bit set
on every byte but the last); `u8`, `i32`, `f32` have their usual meaning; `f32`
arithmetic is IEEE 754 binary32 with round-to-nearest-even and no fused
operations; hashes are SHA-256, written as 64 lower-case hex digits.

## 1. Samples

A capture file is a sequence of **samples**, integers, by one of five formats
(the `--format` names of ld-decode):

| `fmt`  | bytes per group | samples per group | sample value |
|--------|-----------------|-------------------|--------------|
| `s16`  | 2               | 1                 | signed 16-bit, little endian |
| `r16`  | 2               | 1                 | unsigned 16-bit, little endian |
| `s8`   | 1               | 1                 | signed 8-bit |
| `r8`   | 1               | 1                 | unsigned 8-bit |
| `lds`  | 5               | 4                 | Domesday Duplicator packed 10-bit (below) |

`lds`: a group of five bytes `b0..b4` holds four 10-bit values
`t0 = b0<<2 | b1>>6`, `t1 = (b1&63)<<4 | b2>>4`, `t2 = (b2&15)<<6 | b3>>2`,
`t3 = (b3&3)<<8 | b4`. The sample is `(t - 512) << 6`: the 16-bit scale of the
Duplicator's `.s16`.

A file of `size` bytes has `words = size / bytes * samples` samples (integer
division). The `size - words/samples*bytes` bytes after the last whole group
are the **tail**; the archive keeps them in the metadata. The sample values
above, as 32-bit integers, are the **canonical samples** of the track. (For
`s8` they are -128..127, for `r8` 0..255, for `r16` 0..65535.)

Two numbers describe a track's samples: `shift`, the number of low bits that
are zero in every canonical sample (0 when all are zero; 6 for the
Duplicator), and `mean`, the rounded mean of `sample >> shift` over the track
(arithmetic shift, mean as a real number rounded to the nearest integer, ties
away from zero; 0 for an empty track). The predictor works on
`y = (sample >> shift) - mean` (arithmetic shift). Decoding gives
`sample = (y + mean) << shift`.

## 2. Container

The file is Matroska-shaped, written by hand, in this order:

1. **EBML header** (ID `1A45DFA3`) with `EBMLVersion` 1, `EBMLReadVersion` 1,
   `EBMLMaxIDLength` 4, `EBMLMaxSizeLength` 8, `DocType` `"rfx"`,
   `DocTypeVersion` 1, `DocTypeReadVersion` 1.
2. **Segment** (ID `18538067`) with the *unknown* size `01 FF FF FF FF FF FF FF`.
   Everything below is a child of it. A reader walks the children to the end of
   the file.
3. **Info** (ID `1549A966`): `TimestampScale` 1000000, `MuxingApp` and
   `WritingApp` `"rfx"`.
4. **Tracks** (ID `1654AE6B`) with `n + 2` TrackEntry elements (ID `AE`), each
   with `TrackNumber`, `TrackUID` (the same number), `TrackType` `0x21` (not a
   Matroska type: "private"), `CodecID` and `Name`:
   - track numbers `1..n` (the *data tracks*): `CodecID` `"D_RFX/PRED"`,
     `Name` the capture's file name;
   - number `n + 1`: `"D_RFX/META"`, name `"meta"`;
   - number `n + 2`: `"D_RFX/MAP"`, name `"map"`.
5. The **metadata cluster**, then the **map clusters** (section 4).
6. The **data clusters**: for each data track in order, one cluster per segment
   in increasing segment number (section 6).

Every **Cluster** (ID `1F43B675`) holds exactly two children: `Timestamp`
(ID `E7`) and one `SimpleBlock` (ID `A3`). The block data is the track number as
an EBML varint, two zero bytes (relative timestamp), the flag byte `0x80`, and
then the payload. The cluster's `Timestamp` is not a time: it is the segment
number (data tracks), the pair number (map track) or 0 (metadata). There is no
lacing, no Cues and no SeekHead. A reader locates a segment by scanning the
cluster headers once (each is a few bytes; the payloads need not be read) and
keeping, per `(track, timestamp)`, the offset and length of the block payload.

A generic Matroska tool lists the tracks and their blocks but cannot decode
them.

## 3. Metadata

The payload of the block in the cluster of track `n + 1` is one JSON object
(UTF-8, as `serde_json` writes it):

```
{ "format": "rfx", "version": 1, "segment": 262144, "medium": "ld", "cover_url": "covers/a.jpg", "link_url": "https://example.com/disc", "history": [ H0, H1, ... ], "sources": [ T0, T1, ... ] }
```

A reader refuses `format` other than `"rfx"` and `version` other than 1.
`segment` is the number of samples per segment (section 6). `medium` is **what was captured, said of the whole file** (shown as *Source*): `"ld"` (a
LaserDisc), `"vhs"` (a VHS tape), `"vhd"` (a VideoDisc) or `"cvbs"` (a composite signal from something else); it is written only when it is said,
and a file without it, or with another value, is of an **unknown** source. The work that is a LaserDisc's (the TBC curve of section 3.1, and what is made
from it: the correction of the time base, the stack) is done for `"ld"`; for an unknown source a tool asks whether to treat the capture as a
LaserDisc's, and for another source it does not do it. A file made from files that say a source says it when the ones that say anything agree, and says
none when they do not. In the FLAC and raw variant the field is at the root of `rfx.json` (section 9) in the same way. `sources` has one
object per data track, in track-number order (`sources[k]` is track `k + 1`;
the document and the commands count tracks from 0, with 0 the primary). Each
object has these fields; a field marked *default* may be missing and then has
the value given:

| field | type | meaning |
|-------|------|---------|
| `name` | string | file name of the capture (no directory) |
| `size` | integer | bytes of the original file |
| `sha256` | string | hash of the original file's bytes |
| `words` | integer | samples in the file |
| `tail` | array of 0-255 | the bytes past the last whole group |
| `fmt` | string | `s16`, `r16`, `s8`, `r8` or `lds` (default `s16`) |
| `sample_sha256` | string | hash of the canonical samples, each written as 4 bytes little-endian `i32` (default empty) |
| `shift`, `mean` | integer | section 1 |
| `own`, `solo`, `taps`, `ntop`, `ttaps`, `stride`, `every`, `lam_bits` | integer | predictor parameters, section 5 (`solo`, `ntop`, `ttaps` default 0) |
| `refs` | array of integers | the tracks this one is predicted from, each smaller than this track's own number; empty for a track predicted from its own past only |
| `weights` | array of numbers | one weight per entry of `refs` (they add up to 1), or empty for equal weights (default empty) |
| `position` | integer | where the capture stood on the command line when packed (default 0; informational) |
| `noise` | number or null | noise-against-signal estimate used to order the tracks (default null; informational) |
| `sidecars` | array | files that sat beside the capture, kept whole: `{ "name", "sha256", "data": [bytes] }` (default empty; the Duplicator's `.yaml`, at most 1 MiB) |
| `origin` | string or null | name of the compressed file (`.flac`, `.ldf`) the capture was decoded from, if it was (default null) |
| `rate_hz` | number | sample rate of the capture in Hz, from its `.yaml` (`"sample_rate_hz"`) or given when packing; 0 if unknown (default 0) |
| `notes` | string | a note about the capture, free text for people, UTF-8; written only when it is not empty (default empty) |
| `bits` | integer | the bits the samples carry (the rest of each 16-bit sample is zero), as the person who packed it says it; written only when given (default absent, 0) |
| `file_time` | string | when the file the capture was read from was last changed, as UTC in ISO 8601 (`"2023-05-16T18:03:54Z"`), taken when it was packed; written only when known (default absent) |
| `standard` | string | the video standard of the disc, as a person said it: `"pal"`, `"ntsc"`, `"pal-m"`, `"secam"` or `"ntsc-vhd"`; written only when said (default absent) |
| `reference` | string | a reference of the disc (a catalogue number, a title...), free text; written only when said (default absent) |
| `copy` | integer | the number of the **physical copy** of the disc (the exemplar) the capture was made from, 1 or more; written only when said (default absent) |
| `capture` | integer | the number of the **capture** itself, 1 or more (one copy of a disc can be captured several times: it is not the number of the copy); written only when said (default absent) |
| `face` | string | the face of the disc: `"A"`, `"B"`, `"AB"` or `"BA"` (both, in that order, in the capture); written only when said (default absent) |
| ~~`signal`~~ | | retired: what was captured is said of the whole file by `medium` (above). A file that still has the field is read as before and the field is ignored; a tool that writes the file again does not write it |

**The cover of the disc, and its link.** Three more members of the same root object, all optional and said of **the whole file** (not of a capture), the same as
the cover of an LDX file (so that an LDX file made from an `.rfx` one inherits them as they are): `cover` is a picture of the disc (the sleeve, a photograph), a **PNG
or a JPEG** of at most 800 pixels high and 2 MiB, kept whole as Base64 (`cover_type`, `"image/png"` or `"image/jpeg"`, says which; a reader finds it from the start of the
bytes when it is missing); `cover_url` is **where the picture is, instead of in the file**, a web address (`http://` or `https://`) or a path, absolute or relative to
the folder of the `.rfx` file (`covers/side-a.jpg`, `/` between the folders), used when the file keeps no picture of its own; `link_url` is a web address (`http://` or
`https://` only, on one line) that opens when the user clicks the picture (the page of the disc, a database, a video). They are written only when they are said, so that a
file without them is the same bytes as before, and in the FLAC and raw variant they are at the root of `rfx.json` in the same way (section 9). A reader ignores one that
does not fit (a picture that is neither PNG nor JPEG or is too heavy, a link that is not a web address), and **a tool never fetches a web address by itself**: it shows it
and opens it only when the user asks (a file that is given to someone must not make their computer ask a server for anything). A tool that writes a file from one file keeps
its cover; from several, it writes none unless it is given one (the cover of a file that is added to another is not taken), as for `medium` it can be said again or
taken away; `rfx pack` and `rfx tag` say it with `--cover`, `--cover-url` and `--link`.

Unknown fields are ignored. Tools that only want the metadata (`rfx info`,
`rfx info --yaml`, `rfx unpack --meta`) read this one block and nothing else.

### 3.1 The TBC curve: pass 0 of the tracks (optional)

An archive of a LaserDisc capture (`medium` `"ld"`, or treated as one by a person who is asked when the source is unknown; not for another source) may keep the **TBC curve** of its tracks, that is what pass 0 found in their RF: the fields, with their frame codes and the place of each line. From it the
speed of the disc and the time base correction are made, with no need to read the samples again (it takes minutes on a large capture). It
is in an extra **cluster of the metadata track** (track number `n + 1`) with the timestamp **1**, usually at the end of the file (a tool
adds it by appending, without rewriting the archive); when there are several, the last one counts. Its block holds one JSON object:

```
{ "pass0": [ { "track": 1, "system": "ntsc", "rate_hz": 75000000.0,
               "fields": [ { "first": 1, "code": "...", "lines": [ x0, x1, ... ] }, ... ] }, ... ] }
```

`track` counts from 0; `system` is `"ntsc"` or `"pal"`; each field has the parity (`first`, 1 for a first field), its frame code when pass 0
read one (`code`, the text pass 0 writes, absent otherwise) and the sample position of each of its lines (`lines`, as the 64-bit numbers pass 0 finds them, written so that they read back the same to the bit,
increasing; the record of a field may carry lines past its own, which the next field repeats).

The speed of the disc is the spacing of the lines of a field against the nominal line length (63.556 us NTSC, 64 us PAL) at the rate of the
capture, in parts per million: above 0 the disc ran faster (the lines are closer). The **time base correction** puts the line `n` of the
field number `J` at `origin + (262.5 J + n)` nominal line lengths (`312.5` for PAL), the same place in every capture where the field has the
same frame code, so that the captures are lined up with one another as a stacker lines them up; between two lines the capture is stretched
linearly. A field with no code takes the number that follows the field before it.

This is **not** the lag table (section 7), and neither one is derived from the other. A lag table says how far a capture drifted *against
another capture of the archive* (its reference), in whole samples, and nothing of what the disc did in absolute terms: if every capture ran
fast the same way, the tables show nothing. The lines of pass 0 are measured on the RF of one capture alone, against the nominal line length,
so the speed and the time base correction made from them are absolute. A tool that wants to correct the time base of a capture needs them,
never the lag table.

The block is written by `rfx pack --keep-tbc-curve`, by `rfx tbc-curve` on a file that is made (appended, nothing else rewritten) and by rf-packer; a tool that writes another archive from some of its tracks carries the lines of the tracks it copies along with them. A reader that does not know the block ignores it (the metadata is the block of timestamp 0).
### 3.2 A newer copy of the metadata, added at the end (optional)

Metadata that a person changes (the name, the rate, the note, the sidecar files, what is said of the disc and the signal, `medium`, the cover) can be changed **in the file's place**,
with nothing copied and nothing coded again: a tool adds an extra **cluster of the metadata track** (track number `n + 1`) with the timestamp **2**, usually at the end of the file, whose
block is **the whole metadata object of section 3** as it is now. When there are several, the last one counts, and a reader uses it **instead of** the block of timestamp 0. It
describes the same archive: the same number of tracks and the same `segment` (a reader refuses a file where it does not), and the data of the tracks (`sha256`, the predictor
fields, `refs`, `weights`) are those of the first block: only the fields a person says are changed. A tool that writes the archive again writes the metadata that count, as the
block of timestamp 0, and none of the older ones. A reader that does not know this block reads the metadata as they were when the file was written (the block of timestamp 0).
Written by rf-packer (**Update**) and by `rfx` through the library; the TBC curve of section 3.1 is another block (timestamp 1) and is not touched.


### 3.3 The history (optional)

The root object of section 3 may have `history`: a JSON array, **oldest first**, with **one entry for each time a tool wrote or changed the file**. It is the same record as the
history of an LDX file (section 12 of its container format: same members, same rules), so that an LDX file made from an `.rfx` one takes the entries as they are. An entry is an object:

| member | meaning |
|---|---|
| `tool` | the program: `rfx`, `rf-packer`, `rf-analyse`, `rf-requantize` |
| `version` | its version, as it names its versions (free text, not interpreted) |
| `command` | what it did: `pack`, `merge`, `extract`, `remove`, `add`, `tag`, `requantize`, `recode`, `process` (rf-packer writing the list), `edit` (a file written again from others, rf-analyse), `metadata` (a change made in the file's place, section 3.2), `tbc-curve` (section 3.1) |
| `via` | optional: the program that asked this one to do it (the environment variable `RFX_HISTORY_VIA`) |
| `time` | UTC, ISO 8601 (`"2026-11-18T21:25:51Z"`) |
| `detail` | optional: a sentence for a person (the captures packed, the tracks written, the fields changed) |
| `arguments` | optional: the arguments of the command line tool as they were given (a window does not record any: they would be the paths of its own files) |

A tool may add members of its own; a reader ignores those it does not know. **A tool never removes or changes the entry of another**: when it writes a file from others it writes their
entries (as they were read, with the members it does not know) in the order of the files, an entry that is in two of them once, and then its own; when it adds an entry in the file's place
(section 3.2, and the TBC curve of section 3.1, which adds the copy of the metadata with its entry) it writes the whole history with the new entry last. A file with no `history` says
that nothing is recorded, and is the same bytes as before. The history is a record, not a lock: nothing in the file depends on it, and a reader that does not know it ignores it. In the FLAC
and raw variant it is at the root of `rfx.json` in the same way (section 9).


## 4. The map

The map track holds the **lag tables**. Each map cluster (timestamp `0, 1, 2, ...`,
the pair's rank) carries `varint(k) varint(j)` (LEB128, track numbers from 0,
`j < k`) followed by the table of track `k` against reference `j` (section 7).
There is one pair for every `j` in `refs` of track `k`, in increasing order of
`(k, j)`. A track with no references has no table.

## 5. The predictor

The predictor estimates sample `i` of a segment from the samples before it and
from a **reference window**. Its weights come from a recursive weighted
least-squares fit that both the writer and the reader compute from the past
samples only: no weight is stored. The arithmetic is specified exactly, so
that every implementation gets the same bits.

### 5.1 Parameters

Per track (the metadata fields): `own`, `solo`, `taps`, `ntop`, `ttaps`,
`stride`, `every`, `lam_bits`. `stride` and `every` are powers of two. `lam =
f32::from_bits(lam_bits)`, the forgetting factor per covariance update. `solo`
0 means `solo = own`.

`use_ref` is true when `refs` is not empty. The own history length is `O = own`
with references and `O = solo` without. The regressor count is

```
d = O                                     without references
d = O + (2*taps + 1) + ntop*(2*ttaps + 1) with references
```

with `d <= 64`. `dp` is `d` rounded up to a power of two, at least 2.

The writer's levels, for reference (a reader does not need them):

| level | own | solo | plain | taps | ntop | ttaps | stride | every |
|-------|-----|------|-------|------|------|-------|--------|-------|
| 1 | 6 | 8 | 8 | 3 | 2 | 1 | 8 | 128 |
| 2 | 8 | 16 | 16 | 4 | 3 | 1 | 4 | 64 |
| 3 (default) | 8 | 32 | 16 | 6 | 3 | 1 | 1 | 16 |
| 4 | 12 | 48 | 24 | 6 | 4 | 1 | 1 | 16 |

with `lam = (1 - 1/1024)^stride`, computed in double precision and rounded to `f32`. A track predicted from the plain
mean of its references (no channels) stores `ntop` 0 and `own` = the `plain`
value; a track with channels stores `ntop` = min(level's `ntop`, number of
references) and `own` as in the table.

### 5.2 The reference window

For a segment starting at sample `s0` with `n` samples, the window covers the
target positions `p = s0 - taps ... s0 + n + taps - 1` (`len = n + 2*taps`
positions). It has `1 + ntop` **channels**, each `len` values, stored one after
the other with channel `c` at offset `c * l` (the layout is a convention of the
implementation: `l >= len`; the values are what matter).

For a reference track `j` of track `k`, and a target position `p`, the
**reference sample** is

```
x(j, p) = (S_j[p + lag] >> shift_j) - mean_j      if 0 <= p + lag < words_j
        = 0                                        otherwise
```

where `S_j` are the canonical samples of `j`, `shift_j` and `mean_j` are `j`'s,
and `lag` is the lag table's value at `p` (section 7; for `p < 0` the first
lag of the table). Reference samples are exact integers (below 2^24 in
magnitude), converted to `f32`.

- **Channel 0**, the weighted mean: `W[e]` for `e = 0..len-1` is the sum, over
  the entries `r = 0, 1, ...` of `refs` in order, of `w_r * x(refs[r], p)`,
  where `w_r` is `weights[r]` when `weights` has an entry per reference and
  `f32(1) / f32(number of refs)` otherwise. Each product is rounded to `f32`,
  then added to the running sum (starting from 0) in `f32`.
- **Channels `1..ntop`**: the `ntop` **top references**, taken from `refs`
  sorted by `weights`, heaviest first (a stable sort: equal weights keep their
  order in `refs`; with no `weights`, the first `ntop` of `refs`). Channel `c`
  is `x(top_c, p)` alone (weight 1).

### 5.3 Regressors and the prediction

At sample `i` of the segment (counted from 0 at the segment's first sample),
the regressor vector `r` is, in order:

1. the `O` previous samples of the segment, newest first (`y[i-1], y[i-2],
   ...`), the missing ones (before the segment's start) 0;
2. with references: the `2*taps + 1` values `W[i], W[i+1], ..., W[i + 2*taps]`
   of channel 0;
3. with references, for each top channel `c = 1..ntop`, the `2*ttaps + 1` values
   `C_c[i + taps - ttaps], ..., C_c[i + taps + ttaps]` (the middle of the same
   span).

then zeros up to `dp` entries. The weight vector `w` has `dp` entries, all 0 at
the start of a segment; entries past `d` stay 0. The prediction is

```
dot  = tree(r, w)            (below)
p_i  = floor(dot + 0.5)      in f32, then clamped to [-4194304, 4194304], as an i32
```

`tree` is a binary tree sum over `dp` leaves: the products `t[q] = r[q]*w[q]`
(each rounded) for `q = 0..dp-1`; then, with `h = dp/2`, `t[q] = t[q] + t[q+h]`
for `q < h`, then with `h/2`, and so on until `t[0]`. NaNs cannot arise from a
valid stream; a reader may treat them as a corrupt stream.

### 5.4 Learning

After sample `i` is known (`y`), with `r` the regressors that predicted it:

1. **Covariance update**, only when `i mod stride == 0` (`i & (stride-1) == 0`):
   for `p = 0..d-1`: `b[p] = lam*b[p] + r[p]*y`, and for `q = 0..p`:
   `a[p][q] = lam*a[p][q] + r[p]*r[q]`; every product is rounded to `f32`, then
   the sum. `a` (lower triangle, `d x d`) and `b` (`d` entries) start at 0 for
   each segment.
2. **Solve**, only when `i mod every == every - 1` and `i > 4*d`: solve
   `(a + ridge*I) x = b`, with `ridge = (trace(a)/d)*1e-6 + 1e-6` (in `f32`,
   in that order). If the matrix is not positive definite (a pivot
   `<= 0`), `w` keeps its old values; otherwise `w[0..d-1] = x`. Section 5.5.
3. **History**: the regressor vector's own part shifts by one (the old `r[0]`
   becomes `r[1]`, ...) and `r[0] = y`.

### 5.5 The solver

Cholesky factorisation `A = L L^T` of `A = a + ridge*I` (lower triangle), column
by column, then forward and backward substitution; every operation rounded to
`f32` on its own, in this order:

```
for j in 0..d-1:
    v = A[j][j]
    for k in 0..j-1:  v = v - L[j][k]*L[j][k]
    if v <= 0: fail
    L[j][j] = sqrt(v);  rd[j] = 1 / L[j][j]
    for i in j+1..d-1:
        x = A[i][j]
        for k in 0..j-1:  x = x - L[i][k]*L[j][k]
        L[i][j] = x * rd[j]
s = b
for i in 0..d-1:                    (forward)
    s[i] = s[i] * rd[i]
    for i2 in i+1..d-1:  s[i2] = s[i2] - L[i2][i]*s[i]
for i in d-1 down to 0:             (backward)
    s[i] = s[i] * rd[i]
    for i2 in 0..i-1:  s[i2] = s[i2] - L[i][i2]*s[i]
x = s
```

Each product is rounded before the subtraction.

## 6. The data tracks

Each data track is cut into **segments** of `segment` samples (the last one
shorter): segment `q` holds samples `q*segment ... min((q+1)*segment, words) - 1`.
There is one block, in a cluster with timestamp `q`, per segment. Segments are
independent: each starts from empty history, zero weights and a fresh
residual model, so they can be decoded in parallel and in any order, given the
reference tracks' samples.

The block payload is the range-coded residuals `e_i = y_i - p_i` of the
segment (section 8), one per sample, `n` of them. A decoder computes `p_i`,
reads `e_i`, forms `y_i = p_i + e_i`, learns `y_i` (section 5.4) and goes on.
Since the residual model (section 8) uses residuals only, a decoder can
parse all residuals of a segment before it computes a prediction.

To decode a segment of track `k`: decode its residuals; build the window from
the reference tracks (`refs`), which are tracks `< k` and so can be decoded
first; run the predictor; convert with `sample = (y + mean) << shift`. Writing
the samples in the track's format and appending `tail` gives the original file;
its SHA-256 is `sha256`.

## 7. Lag tables

A lag table is an integer **step function** of the target position: positions
`pos[0] = 0 < pos[1] < ... < pos[m-1]` and lags `lag[0..m-1]`; the lag at `p` is
`lag[i]` for the largest `i` with `pos[i] <= p` (`lag[0]` for `p < 0`).
Between two captures of one disc the lag drifts slowly (a sample every so many
thousand samples) and jumps where the capture skipped or repeated something.

Encoding (`m >= 1`):

```
varint(m)  varint(unit)  varint(pos[0] = 0)  varint(zigzag(lag[0]))  range-coded stream
```

`unit` is the greatest common divisor of the gaps `pos[i] - pos[i-1]` (1 when
`m = 1`). `zigzag(v) = (v << 1) ^ (v >> 63)` (64-bit). The range-coded stream
(section 8.1, a fresh encoder) holds, for `i = 1..m-1`, a **gap** and a **step**:
`gap = (pos[i] - pos[i-1]) / unit` and `step = lag[i] - lag[i-1]` (a decoder
adds `gap*unit` and `step`, with wrapping arithmetic). The model, a set of
adaptive bits (`P2`, section 8.1) that starts fresh with all probabilities at
one half, `prev_gap = 1`, `prev_mag = 0`, `prev_up = 0`, `prev_sign = 0`:

**Gap.** `d = gap - prev_gap` (signed), `mag = |d|`, `nb` = bit length of `mag`
(0 for 0), `c = min(bit length of prev_gap, 23)`.
- `nb` ones, each with `cls[c][j]` for `j = 0..nb-1`, then a zero with
  `cls[c][nb]` (omitted if `nb = 64`);
- if `nb >= 2`: the bit `(mag >> (nb-2)) & 1` with `mant[nb]`, then the
  `nb - 2` bits below it, raw (`direct`, high bit first; in pieces of at most
  32 bits);
- if `nb >= 1`: the sign (1 if `d < 0`) with `sign[prev_sign]`, and
  `prev_sign = 1 + sign`; if `nb = 0`, `prev_sign = 0`;
- `prev_gap = gap`.

**Step.** `mag = |step|`:
- if `1 <= mag <= 4`: bit 0 with `esc`; then `mag - 1` ones, each with
  `smag[prev_mag][j-1]` for `j = 1..mag-1`, then, if `mag < 4`, a zero with
  `smag[prev_mag][mag-1]`; then the direction (1 if `step > 0`) with
  `same[prev_up]`; `prev_up` = direction, `prev_mag = mag - 1`;
- otherwise: bit 1 with `esc`; `z = zigzag(step)`, then the bit length of `z` as
  7 raw bits and `z` itself in that many raw bits (high first).

Arrays: `cls` 24 x 65, `mant` 65, `sign` 3, `esc` 1, `same` 2, `smag` 4 x 3,
all of `P2`.

### 7.1 Where the lags come from (informative)

A reader needs only the table; a writer makes it from where the *lines* of each capture stand. Each capture is located line by line
(the "pass 0" of ld-decode: for every field, the sample position of each of its lines, and the frame code read from its VBI lines),
the fields of two captures with the same frame code and parity (the first such field of each) are paired, and their lines give pairs
(position in the target, position in the reference), sorted by the first. The lag at a sample `p` of the target is the position in
the reference interpolated linearly between the pairs on each side of `p`, minus `p` (the lag of the first or the last pair outside
the pairs). It is taken every 64 samples, averaged over 16 lines, and made a step function: a value is kept until the average
leaves it by more than a *hysteresis* (0.75 sample, or 1.5 for the coarser tables), and then becomes the nearest integer.
The tables are therefore not unique, and two writers need not agree on them; any table is correct as long as the predictor and the
reader use the same one, which is why it is stored. `rfx pack` locates the lines itself from the RF of each capture (a port of the
`rfsync` module of ld-decode-rust, which gives the same positions as ld-decode's own pass 0), or reads dumps of ld-decode's pass 0
(`--pass0`), or runs ld-decode (`--ld-decode`).

## 8. Range coder and residual model

### 8.1 Range coder

A carry-propagating range coder of the LZMA family, 32-bit range, `low` 64-bit.

Encoder: `low = 0`, `range = 0xFFFFFFFF`, `cache = 0`, `cache_size = 1`.
- `shift_low`: if `(low as u32) < 0xFF000000` or `low >> 32 != 0`: let `carry =
  low >> 32`; output `cache + carry` and then `cache_size - 1` bytes `0xFF +
  carry` (all mod 256); set `cache = (low >> 24) & 0xFF`, `cache_size = 0`.
  Then `cache_size += 1`, `low = (low & 0x00FFFFFF) << 8`.
- While `range < 2^24`: `range <<= 8`, `shift_low`.
- `bit(P2 p, b)`: `bound = (range >> 15) * p15(p)`; if `b = 0`: `range = bound`;
  else `low += bound`, `range -= bound`; then `p.learn(b)` and normalise.
- `direct(value, n)`: for each of the `n` bits, high first: `range >>= 1`; if the
  bit is 1, `low += range`; normalise.
- `finish`: five `shift_low`.

The first byte output is always 0. Decoder: skip that first byte, read the next
4 bytes into `code` (big endian), `range = 0xFFFFFFFF`; `bit`: `bound` as above;
if `code < bound`: `range = bound`, bit 0; else `code -= bound`, `range -=
bound`, bit 1; learn; normalise (`range <<= 8`, `code = (code << 8) | next byte`,
bytes past the end read as 0). `direct`: per bit `range >>= 1`; if `code >=
range`: `code -= range`, bit 1; normalise. A stream that needs more than 8
bytes past its end is corrupt.

**`P2`** is a pair of 16-bit estimates `(f, s)` of the probability of a zero
bit, both starting at 32768. `p15 = clamp((f + s) >> 2, 24, 32744)`. After a bit
`0`: `f += (65535 - f) >> 5`, `s += (65535 - s) >> 8`; after a bit `1`:
`f -= f >> 5`, `s -= s >> 8`.

### 8.2 Residual model

Every segment starts with a fresh model: all `P2` at their initial value and
`avg = 64`. For each residual `e` (an `i32`):

```
u = (e << 1) ^ (e >> 31)  (as u32);   v = u + 1;   nb = floor(log2(v))
bl = bit length of avg;   second = (avg >> (bl-2)) & 1 if bl >= 2 else 0
c  = min(2*bl + second, 47)
```

1. `nb` ones then a zero (`nb` is at most 31), the `j`-th with
   `unary[c][j]`;
2. if `nb >= 1`: `top = (v >> (nb-1)) & 1` with `m1[nb]`;
3. if `nb >= 2`: `(v >> (nb-2)) & 1` with `m2[nb][top]`;
4. if `nb >= 3`: the low `nb - 2` bits of `v`, raw (`direct`).

Then `avg = avg - (avg >> 4) + min(u, 2^20)`. Arrays: `unary` 48 x 33, `m1` 33,
`m2` 33 x 2, all `P2`. The decoder inverts this: the unary run gives `nb` (at
most 32), the bits rebuild `v`, `u = v - 1`, `e = (u >> 1) ^ -(u & 1)`.

The model reads past residuals only (through `avg`), never a prediction.

## 9. The FLAC and raw variants

`rfx pack --flac` (off by default) replaces the predictor with FLAC, so that the
file is an ordinary Matroska audio file that any audio or video program opens.
There is no prediction between tracks, and the file is larger (about 28% of the
capture's size instead of 24% on the Duplicator's captures). `rfx pack --raw` does
the same with the samples as they are, as 16-bit PCM: the file is as large as the
captures, and nothing has to be decoded to read it. Both files are written by
ffmpeg's Matroska muxer and differ only in the codec of their tracks and in the
field `codec` of `rfx.json`; a reader needs only the following.

- **DocType** `matroska`. One audio track per capture, in the order of the captures,
  mono, 16-bit, with the sample rate `rate_hz / 1000` (an RF rate of 75 MHz is
  `75000` Hz; the FLAC header cannot say more, and the raw variant keeps the same
  rate), the track's `Name`/title the capture's name.
  - **FLAC variant** (`codec` `"flac"`): `CodecID` `A_FLAC`. The `CodecPrivate` is the
    FLAC stream header: `"fLaC"` and a STREAMINFO block (a reader accepts the header
    with or without the `fLaC` marker). Each block holds one FLAC frame. The frames of
    a stream have a fixed block size (STREAMINFO minimum = maximum); frame `f` holds
    samples `f*N` to `f*N + N - 1`, and the last frame is shorter.
  - **Raw variant** (`codec` `"raw"`): `CodecID` `A_PCM/INT/LIT`, 16 bits, signed,
    little endian, no `CodecPrivate`. The samples of the track are those of the
    original written one after the other, `2 * words` bytes in all, in the blocks in
    order.
- **Attachment** named `rfx.json` (MIME `application/json`): one JSON object
  `{ "format": "rfx", "codec": "flac" or "raw", "version": 1, "medium": "ld", "tracks": [ ... ] }` (`medium`, `cover`, `cover_type`, `cover_url`, `link_url` and `history` as in section 3, only when they are said) with
  one entry per audio track, in order, in the schema of section 3 with the
  predictor fields (`own` ... `lam_bits`, `refs`, `weights`) zero or empty.
- **Samples.** The samples `s` of the stream (FLAC or PCM, 16-bit signed) relate to the canonical
  samples `v` of section 1 by: `s16`, `lds`: `s = v`; `s8`: `s = v * 256`; `r8`:
  `s = (v - 128) * 256`; `r16`: `s = v - 32768`. The original file is rebuilt
  as in section 6 (samples written in the track's format, then `tail`) and
  checked against `sha256`.

`unpack`, `info`, `merge`, `extract`, `remove` and `add` of `rfx` read these variants too (a reader tells them apart by `codec`), and so does
ld-decode. There is nothing to keep or to lose in an edit, as the tracks do not refer to each other: a track is unpacked and written again
with the others, in the variant of the first file; files of the predictor and of the variants are not written together.

**Reading at any place.** A reader finds the samples of track `n` (the audio track with the `n`-th smallest track number; the attachment is not
a track) from the blocks of the file, in the order they have in it: each block of a raw track holds `len / 2` samples, and each block of a FLAC
track holds one frame, so `N` samples (`N` the fixed block size of the STREAMINFO), which gives the first sample of every block. It reads the
blocks that hold the samples it wants: raw ones are the samples, and the FLAC frames are decodable from any frame of the stream when the
stream header (`"fLaC"` and STREAMINFO, made the last metadata block) is put in front of them. The timestamps of the blocks are in
milliseconds, which is more than the samples of a stream at 75 kHz (a millisecond is 75 samples): a reader that seeks by them is wrong by
some tens of samples, and one that counts the samples is exact.

## 10. What a reader must check

- the DocType, `format`, `version`, and that `refs` of a track only name
  earlier tracks;
- that every segment of every track has a block, and that the lag tables
  needed exist (`(k, j)` for each `j` in `refs`);
- after decoding, the SHA-256 of the rebuilt file (or, when written in another
  format, `sample_sha256`).

`rfx pack` checks each segment by decoding it again (and the GPU path against
the CPU's bits) unless `--no-verify` is given.

## 11. Reference implementation

The Rust files below are those of the branch `legacy/rfx-packer` of ld-decode-rust, which has the writer
and the reader; `vrunk11_main` has the reader only (`pack.rs` there is `archive.rs`, without the packing).

| part | file |
|------|------|
| container | `crates/rfx/src/ebml.rs` |
| metadata, packing, unpacking | `crates/rfx/src/pack.rs` |
| sample formats | `crates/rfx/src/fmt.rs` |
| predictor (CPU) | `crates/rfx/src/pred.rs` |
| predictor (OpenCL, same bits) | `crates/rfx/src/kernel.cl`, `gpu.rs`, `gpupipe.rs` |
| segments | `crates/rfx/src/seg.rs` |
| range coder, residual model | `crates/rfx/src/rc.rs`, `model.rs` |
| lag tables | `crates/rfx/src/align.rs` |
| random-access reader for ld-decode | `crates/rfx/src/reader.rs` |
| pass 0, the lines of a capture from its RF | `crates/ld-decode-cli/src/rfsync.rs` (and `stack.rs`) |
| FLAC variant (the raw variant has no Rust writer yet) | `crates/rfx/src/flacmode.rs` |

The C++ tools of this repository (`src/library/`) implement the same format and
are checked against that implementation: packing the same captures gives the
same file, byte for byte, and `tests/library_tests.cpp` holds the coded bytes of
fixed segments, as the reference writes them, for every predictor level.

| part | file |
|------|------|
| container | `src/library/ebml.cpp` |
| metadata | `src/library/metadata.cpp` |
| packing, unpacking, editing | `src/library/packer.cpp`, `archive.cpp`, `edit.cpp` |
| sample formats | `src/library/sampleformat.cpp` |
| predictor (CPU) | `src/library/predictor.cpp` |
| predictor (OpenCL, same bits) | `src/library/kernel.cl`, `opencl.cpp`, `gpupredictor.cpp`, `gpupipeline.cpp` |
| segments | `src/library/segment.cpp` |
| range coder, residual model | `src/library/rangecoder.h`, `residualmodel.cpp` |
| lag tables | `src/library/lagtable.cpp` |
| pass 0 (lines and frame codes from the RF), dumps, pairing of fields | `src/library/rfsync.cpp`, `alignment.cpp` |
| reading at any place (the samples of any track over any range, decoding only the segments needed) | `src/library/trackreader.cpp`, `refwindow.cpp` (the FLAC and raw variants: the blocks are indexed, `indexStored`) |
| reference windows | `src/library/refwindow.cpp` |
| FLAC and raw variants (through ffmpeg) | `src/library/flacmode.cpp` |
