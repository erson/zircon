import React, { useState, useEffect, useRef } from "react";
import { createRoot } from "react-dom/client";
import {
  Undo2,
  Redo2,
  Eye,
  ArrowUpRight,
  Pencil,
  CloudCheck,
  MousePointer2,
  Type,
  Image,
  Smile,
  Shapes,
  Link,
  Minus,
  Plus,
  Trash2,
  RotateCw,
  Copy,
  Layers,
  X,
} from "lucide-react";
import "./style.css";

const item = (kind, value, x, y, size, angle = 0, style = "") => ({
  kind,
  value,
  x,
  y,
  size,
  angle,
  style,
});
const sample = {
  title: "Yaz günlüğü",
  items: [
    item("text", "Yaz günlüğü", 35, 30, 101, 0, "title"),
    item("text", "Ege, 2026", 69, 175, 58, -6, "date"),
    item("image", "/sea.jpg", 49, 261, 427, -6, "sea"),
    item("image", "/lemon.jpg", 697, 61, 260, 10, "lemon"),
    item("art", "heart", 625, 24, 82, -9),
    item("art", "sun", 472, 190, 184, -10),
    item("text", "biraz deniz,\nbolca güneş.", 551, 375, 58, -7),
    item("art", "arrow", 523, 502, 123),
    item("art", "star", 825, 456, 137, 10),
  ],
};
function Art({ name }) {
  const points = Array.from({ length: 24 }, (_, i) => {
    const a = (i * Math.PI) / 12,
      r = i % 2 ? 34 : 46;
    return [50 + r * Math.cos(a), 50 + r * Math.sin(a)].join(",");
  }).join(" ");
  return (
    <svg
      viewBox="0 0 100 100"
      width="100%"
      fill="none"
      strokeLinejoin="round"
      strokeLinecap="round"
      aria-label={name}
    >
      {name === "sun" ? (
        <>
          <polygon
            points={points}
            stroke="white"
            strokeWidth="9"
            fill="orange"
          />
          <polygon
            points={points}
            stroke="#ffa604"
            strokeWidth="3"
            fill="#ffa604"
          />
          <circle cx="50" cy="50" r="27" fill="#ffca24" />
          <path
            stroke="#161105"
            strokeWidth="3.6"
            d="M42 41v6M57 41v6M33 54Q50 78 67 54"
          />
        </>
      ) : name === "heart" ? (
        <path
          d="M43 91Q-13 26 14 10Q33 -1 48 29Q83 -12 94 12Q104 35 43 91Z"
          fill="#ff6293"
          stroke="white"
          strokeWidth="7"
        />
      ) : name === "arrow" ? (
        <path
          stroke="#16130f"
          strokeWidth="3"
          d="M87 8Q74 47 9 43M23 34L8 43L20 56"
        />
      ) : (
        <g stroke="#172edf" strokeWidth="3.4">
          <path d="M48 31Q62 -18 62 29Q62 35 69 33Q126 34 70 49Q61 51 68 63Q99 116 54 70Q49 64 43 71Q1 111 30 61Q35 54 20 50Q-25 31 36 36Q45 38 48 31Z" />
          <path
            strokeDasharray="1 9"
            strokeWidth="4"
            d="M15 42L85 42M55 17L47 53L23 79M47 49L73 79"
          />
        </g>
      )}
    </svg>
  );
}
function Block({ b, preview }) {
  if (b.kind === "image")
    return (
      <img
        draggable={false}
        alt={
          b.style === "sea"
            ? "Ege kıyısı"
            : b.style === "lemon"
              ? "Limonlar"
              : "Fotoğraf"
        }
        src={b.value}
      />
    );
  if (b.kind === "art") return <Art name={b.value} />;
  if (b.kind === "link" && preview && /^https?:\/\//i.test(b.url))
    return (
      <a href={b.url} target="_blank" rel="noopener noreferrer">
        {b.value} ↗
      </a>
    );
  return b.value;
}
function Btn({ label, children, ...rest }) {
  return (
    <button type="button" title={label} aria-label={label} {...rest}>
      {children}
    </button>
  );
}
const key = "pano-draft-v1";
function Editor({ published }) {
  const [page, setPage] = useState(
    () =>
      published || JSON.parse(localStorage.getItem(key) || "null") || sample,
  );
  const [history, setHistory] = useState([]),
    [future, setFuture] = useState([]);
  const [selected, select] = useState(-1),
    [preview, view] = useState(!!published),
    [zoom, setZoom] = useState(100);
  const [panel, open] = useState(""),
    [saved, save] = useState(true),
    [url, share] = useState(""),
    [error, warn] = useState("");
  const file = useRef(),
    drag = useRef(),
    dialog = useRef();
  const [fit, resize] = useState(1);
  const b = page.items[selected];
  useEffect(() => {
    function layout() {
      const w = innerWidth,
        h = innerHeight,
        mobile = w < 700;
      resize(
        Math.min(
          (w - (published ? 0 : preview ? 24 : mobile ? 24 : 175)) / 1000,
          (h - (published ? 0 : preview ? 100 : mobile ? 190 : 170)) / 630,
          1.45,
        ),
      );
    }
    layout();
    window.addEventListener("resize", layout);
    return () => window.removeEventListener("resize", layout);
  }, [preview, published]);
  useEffect(() => {
    document.title = page.title + " · pano";
    if (!published && !drag.current)
      try {
        localStorage.setItem(key, JSON.stringify(page));
        save(true);
      } catch {
        save(false);
      }
  }, [page, published]);
  useEffect(() => {
    if (panel) dialog.current.showModal();
    else dialog.current?.close();
  }, [panel]);
  const scale = Math.max(0.12, fit * (preview ? 1 : zoom / 100));
  function commit(next, prev = page) {
    setHistory((h) => [...h.slice(-29), prev]);
    setFuture([]);
    setPage(next);
  }
  function update(i, props) {
    return {
      ...page,
      items: page.items.map((a, j) => (j === i ? { ...a, ...props } : a)),
    };
  }
  function add(a) {
    if (page.items.length >= 200) {
      open("");
      warn("Sayfa başına en fazla 200 öğe eklenebilir.");
      return;
    }
    commit({ ...page, items: [...page.items, a] });
    select(page.items.length);
    open("");
  }
  function remove() {
    commit({ ...page, items: page.items.filter((_, i) => i !== selected) });
    select(-1);
  }
  function undo(back) {
    const stack = back ? history : future;
    if (!stack.length) return;
    setPage(stack.at(-1));
    (back ? setHistory : setFuture)(stack.slice(0, -1));
    (back ? setFuture : setHistory)((s) => [...s, page]);
    select(-1);
  }
  function start(e, i) {
    if (preview || e.button !== 0) return;
    e.stopPropagation();
    select(i);
    e.currentTarget.setPointerCapture(e.pointerId);
    drag.current = { page, x: e.clientX, y: e.clientY, i };
  }
  function move(e) {
    const d = drag.current;
    if (!d) return;
    const a = d.page.items[d.i],
      x = a.x + (e.clientX - d.x) / scale,
      y = a.y + (e.clientY - d.y) / scale;
    setPage(
      update(d.i, {
        x: Math.max(0, Math.min(950, x)),
        y: Math.max(0, Math.min(590, y)),
      }),
    );
  }
  function end() {
    const d = drag.current;
    drag.current = null;
    if (d && page !== d.page) commit({ ...page }, d.page);
  }
  async function upload(e) {
    const f = e.target.files[0];
    if (!f) return;
    e.target.value = "";
    try {
      const bitmap = await createImageBitmap(f),
        canvas = document.createElement("canvas"),
        s = Math.min(1, 1300 / Math.max(bitmap.width, bitmap.height));
      canvas.width = bitmap.width * s;
      canvas.height = bitmap.height * s;
      canvas
        .getContext("2d")
        .drawImage(bitmap, 0, 0, canvas.width, canvas.height);
      bitmap.close();
      add(item("image", canvas.toDataURL("image/jpeg", 0.86), 300, 140, 300));
    } catch {
      warn("Fotoğraf okunamadı.");
    }
  }
  async function publish() {
    open("Yayınla");
    share("");
    warn("");
    try {
      const res = await fetch("/publish", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(page),
      });
      if (!res.ok) throw Error();
      share(await res.text());
    } catch {
      warn("Yayınlanamadı. Sunucuyu ve sayfa boyutunu kontrol et.");
    }
  }
  function submit(e) {
    e.preventDefault();
    const form = new FormData(e.target),
      value = String(form.get("value")).trim(),
      url = form.get("url");
    if (!value) return;
    if (panel === "Sayfa adı") commit({ ...page, title: value });
    else if (panel === "Düzenle") commit(update(selected, { value, url }));
    else add({ ...item(url ? "link" : "text", value, 340, 265, 46), url });
    open("");
  }
  const link =
    panel === "Bağlantı" || (panel === "Düzenle" && b?.kind === "link");
  return (
    <div className={published ? "public" : preview ? "preview" : "editor"}>
      {!published && (
        <header>
          <strong>
            <img src="/pano.svg" alt="" />
            pano
          </strong>
          <button
            className="name"
            aria-label="Sayfa adı"
            onClick={() => open("Sayfa adı")}
          >
            <Pencil size={17} />
            <span>{page.title}</span>
          </button>
          <small>
            <CloudCheck size={21} />
            {saved ? "Kaydedildi" : "Kayıt alanı dolu"}
          </small>
          <div className="actions">
            {!preview && (
              <>
                <Btn
                  label="Geri al"
                  disabled={!history.length}
                  onClick={() => undo(true)}
                >
                  <Undo2 />
                </Btn>
                <Btn
                  label="Yinele"
                  disabled={!future.length}
                  onClick={() => undo(false)}
                >
                  <Redo2 />
                </Btn>
              </>
            )}
            <button
              className="pill"
              onClick={() => {
                view(!preview);
                select(-1);
              }}
            >
              {preview ? (
                <>
                  <Pencil />
                  Düzenle
                </>
              ) : (
                <>
                  <Eye />
                  Önizle
                </>
              )}
            </button>
            <button className="black pill" onClick={publish}>
              Yayınla <ArrowUpRight />
            </button>
          </div>
        </header>
      )}
      <main onPointerDown={() => select(-1)}>
        <div
          className="frame"
          style={{ width: 1000 * scale, height: 630 * scale }}
        >
          <section
            style={{ transform: "scale(" + scale + ")" }}
            aria-label={page.title}
          >
            {page.items.map((a, i) => (
              <div
                key={i}
                className={[
                  "block",
                  a.kind,
                  a.style,
                  i === selected ? "selected" : "",
                ].join(" ")}
                style={{
                  left: a.x,
                  top: a.y,
                  transform: "rotate(" + a.angle + "deg)",
                  ...(["art", "image"].includes(a.kind)
                    ? { width: a.size }
                    : { fontSize: a.size }),
                }}
                tabIndex={preview ? undefined : 0}
                onFocus={() => !preview && select(i)}
                onKeyDown={(e) => {
                  if (preview) return;
                  if (e.key === "Delete" || e.key === "Backspace") remove();
                  if (e.key === "Enter" && ["text", "link"].includes(a.kind))
                    open("Düzenle");
                  if (e.key.startsWith("Arrow")) {
                    e.preventDefault();
                    commit(
                      update(i, {
                        x: a.x + ({ ArrowLeft: -5, ArrowRight: 5 }[e.key] || 0),
                        y: a.y + ({ ArrowUp: -5, ArrowDown: 5 }[e.key] || 0),
                      }),
                    );
                  }
                }}
                onPointerDown={(e) => start(e, i)}
                onPointerMove={move}
                onPointerUp={end}
                onPointerCancel={end}
                onDoubleClick={() =>
                  !preview &&
                  ["text", "link"].includes(a.kind) &&
                  open("Düzenle")
                }
              >
                <Block b={a} preview={preview} />
              </div>
            ))}
          </section>
        </div>
      </main>
      {!preview && (
        <>
          <nav>
            {[
              [MousePointer2, "Seç", () => select(-1)],
              [Type, "Metin"],
              [Image, "Fotoğraf", () => file.current.click()],
              [Smile, "Çıkartma"],
              [Shapes, "Şekil"],
              [Link, "Bağlantı"],
            ].map(([Icon, label, action]) => (
              <Btn
                key={label}
                label={label}
                onClick={action || (() => open(label))}
              >
                <Icon />
              </Btn>
            ))}
          </nav>
          <input
            hidden
            ref={file}
            type="file"
            accept="image/png,image/jpeg,image/webp"
            onChange={upload}
          />
          <div className="zoom">
            <Btn
              label="Uzaklaştır"
              onClick={() => setZoom(Math.max(40, zoom - 10))}
            >
              <Minus />
            </Btn>
            <button onClick={() => setZoom(100)}>{zoom}%</button>
            <Btn
              label="Yakınlaştır"
              onClick={() => setZoom(Math.min(200, zoom + 10))}
            >
              <Plus />
            </Btn>
          </div>
          {b && (
            <aside>
              {["text", "link"].includes(b.kind) && (
                <Btn label="Düzenle" onClick={() => open("Düzenle")}>
                  <Pencil />
                </Btn>
              )}
              <Btn
                label="Küçült"
                onClick={() =>
                  commit(update(selected, { size: Math.max(15, b.size * 0.9) }))
                }
              >
                <Minus />
              </Btn>
              <Btn
                label="Büyüt"
                onClick={() =>
                  commit(
                    update(selected, { size: Math.min(800, b.size * 1.1) }),
                  )
                }
              >
                <Plus />
              </Btn>
              <Btn
                label="Döndür"
                onClick={() =>
                  commit(update(selected, { angle: b.angle + 15 }))
                }
              >
                <RotateCw />
              </Btn>
              <Btn
                label="Öne getir"
                onClick={() => {
                  commit({
                    ...page,
                    items: [...page.items.filter((_, i) => i !== selected), b],
                  });
                  select(page.items.length - 1);
                }}
              >
                <Layers />
              </Btn>
              <Btn
                label="Çoğalt"
                onClick={() => add({ ...b, x: b.x + 20, y: b.y + 20 })}
              >
                <Copy />
              </Btn>
              <Btn label="Sil" onClick={remove}>
                <Trash2 />
              </Btn>
            </aside>
          )}
        </>
      )}
      {!published && (
        <dialog ref={dialog} onCancel={() => open("")}>
          <div className="row">
            <h2>{panel}</h2>
            <Btn
              label="Kapat"
              onClick={() => {
                open("");
                warn("");
              }}
            >
              <X />
            </Btn>
          </div>
          {panel === "Yayınla" ? (
            url ? (
              <>
                <p>Sayfan bu bilgisayarda yayında.</p>
                <a href={url} target="_blank" rel="noopener">
                  {url}
                </a>
                <button
                  className="black pill"
                  onClick={async (e) => {
                    const btn = e.currentTarget;
                    try {
                      await navigator.clipboard.writeText(url);
                      btn.textContent = "Kopyalandı";
                    } catch {
                      warn("Adresi seçip kopyala.");
                    }
                  }}
                >
                  Bağlantıyı kopyala
                </button>
              </>
            ) : (
              error || "Hazırlanıyor…"
            )
          ) : panel === "Çıkartma" || panel === "Şekil" ? (
            <div className="choices">
              {(panel === "Şekil"
                ? ["●", "■", "▲", "◆"]
                : ["sun", "star", "heart", "arrow", "🌷", "🍒", "🦋", "🐚"]
              ).map((v, i) => (
                <button
                  key={v}
                  onClick={() =>
                    add(item(v.length > 2 ? "art" : "text", v, 425, 220, 120))
                  }
                >
                  {v.length > 2 ? <Art name={v} /> : v}
                </button>
              ))}
            </div>
          ) : (
            panel && (
              <form key={panel} onSubmit={submit}>
                <textarea
                  aria-label="Metin"
                  required
                  maxLength={300}
                  name="value"
                  defaultValue={
                    panel === "Sayfa adı"
                      ? page.title
                      : panel === "Düzenle"
                        ? b?.value
                        : ""
                  }
                  placeholder={link ? "Bağlantı metni" : "Buraya yaz…"}
                />
                {link && (
                  <input
                    name="url"
                    required
                    type="url"
                    pattern="https?://.+"
                    defaultValue={panel === "Düzenle" ? b?.url : ""}
                    placeholder="https://"
                  />
                )}
                <button className="black pill">Tamam</button>
                {panel === "Sayfa adı" && (
                  <button
                    type="button"
                    className="blank"
                    onClick={() => {
                      select(-1);
                      commit({ title: "Yeni sayfa", items: [] });
                      open("");
                    }}
                  >
                    Boş sayfayla başla
                  </button>
                )}
              </form>
            )
          )}
        </dialog>
      )}
      {!saved && !preview && (
        <span className="error">
          Alan dolu. Son değişiklikler kaydedilmedi.
        </span>
      )}
      {error && !panel && (
        <button className="error" onClick={() => warn("")}>
          {error}
        </button>
      )}
    </div>
  );
}
const root = createRoot(document.getElementById("root"));
const id =
  document.body.dataset.page || new URLSearchParams(location.search).get("p");
if (id && /^[a-f0-9]{24}$/.test(id))
  fetch("/pages/" + id + "/page.json")
    .then((r) => r.json())
    .then((data) => root.render(<Editor published={data} />))
    .catch(() => root.render("Sayfa bulunamadı."));
else if (location.port === "18746") root.render("Pano · Yayın bağlantını aç.");
else root.render(<Editor />);
