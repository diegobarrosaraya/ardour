/*
 * T0.17  A window that is already mapped changes its scale, and every region
 *        is painted at the new scale.
 *
 * Diego opened Audio/MIDI Setup (a fixed size dialog) on sway, changed the
 * buffer size, and widgets of the dialog went blank.  The compositor had put
 * the mapped dialog on the other output: wp_fractional_scale said 120 where it
 * had said 180, wl_surface sent enter, leave and preferred_buffer_scale, and
 * the viewport destination was unset.  T0.16 covers new surfaces.  This test
 * covers a surface that is mapped, has settled at one scale, and then flips.
 *
 * The window has labels, entries, combo boxes, a spin button, buttons, insensitive
 * widgets and a drawing area that paints a known pattern (8x8 logical cells).
 * The fractional scale path is forced, so weston (which has wp_viewporter but no
 * wp_fractional_scale) runs the viewport path.  For each pair of scales
 *   120 to 180, 180 to 120, 180 to 150, 150 to 240, 240 to 120, 120 to 240
 * the window settles at the first scale.  Then the second scale arrives through
 * the real listeners (leave, enter, preferred_scale, preferred_buffer_scale) with
 *   idle            nothing else happens
 *   frame-held      a frame callback is withheld and a commit is wanted
 *   buffer-held     buffer releases are withheld
 *   configure       the window gets a new size in the same dispatch
 *   in-expose       the change arrives in the middle of an expose
 * After the window is quiet, the test requires:
 *   - the store has the size of the final scale,
 *   - the viewport destination is the logical size at a fractional scale and unset
 *     (-1, -1) at an integer scale, and the buffer scale agrees,
 *   - the last committed buffer equals the back store,
 *   - every cell of the pattern has its colour,
 *   - after a full invalidate and redraw, nothing changed (a fresh draw at that scale),
 *   - every pixel that changed between two commits lies inside the damage_buffer
 *     rectangles sent with the later commit (a GPU compositor copies only the damage;
 *     pixman reads the whole buffer and hides a violation).
 * On X11 only the plain checks run (no hooks).
 */
#include "common.h"
#include <ydk/gdkm9-wayland.h>
#include <ydk/gdkm10-wayland.h>

#define WIN_W 560
#define WIN_H 520
#define CELL 8
#define N_ITEMS 24

typedef struct
{
  int      w, h;       /* pixels */
  guint    scale120;   /* device pixels per logical pixel times 120, 120 when read without hooks */
  guint32 *px;
} Snap;

static GtkWidget *g_da;
static void (*g_expose_hook) (void);

static guint32
cell_color (int cx, int cy)
{
  guint r = (cx * 37 + 11) & 0xff, g = (cy * 53 + 29) & 0xff;
  guint b = ((cx + cy) & 1) ? 0xf0 : 0x30;
  /* never the window background, never black */
  return (r << 16) | (g << 8) | b;
}

static gboolean
da_expose (GtkWidget *w, GdkEventExpose *e, gpointer data)
{
  cairo_t *cr = gdk_cairo_create (w->window);
  int x, y;

  if (g_expose_hook)
    {
      void (*h) (void) = g_expose_hook;
      g_expose_hook = NULL;
      h ();            /* the flip arrives in the middle of the first paint */
      cairo_destroy (cr);
      cr = gdk_cairo_create (w->window);
    }

  gdk_cairo_rectangle (cr, &e->area);
  cairo_clip (cr);
  for (y = 0; y < w->allocation.height; y += CELL)
    for (x = 0; x < w->allocation.width; x += CELL)
      {
        guint32 c = cell_color (x / CELL, y / CELL);
        cairo_set_source_rgb (cr, ((c >> 16) & 0xff) / 255.0, ((c >> 8) & 0xff) / 255.0, (c & 0xff) / 255.0);
        cairo_rectangle (cr, x, y, CELL, CELL);
        cairo_fill (cr);
      }
  cairo_destroy (cr);
  return TRUE;
}

static GtkWidget *
make_combo (int base)
{
  GtkWidget *c = gtk_combo_box_new_text ();
  int i;
  for (i = 0; i < N_ITEMS; i++)
    {
      char *s = g_strdup_printf ("Entry %d (%d samples)", base + i, 16 << (i % 8));
      gtk_combo_box_append_text (GTK_COMBO_BOX (c), s);
      g_free (s);
    }
  gtk_combo_box_set_active (GTK_COMBO_BOX (c), 2);
  return c;
}

static GtkWidget *
make_window (gboolean resizable)
{
  GtkWidget *win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
  GtkWidget *box = gtk_vbox_new (FALSE, 4), *tab = gtk_table_new (6, 2, FALSE), *da, *w;

  gtk_window_set_default_size (GTK_WINDOW (win), WIN_W, WIN_H);
  gtk_window_set_resizable (GTK_WINDOW (win), resizable);
  gtk_container_set_border_width (GTK_CONTAINER (box), 6);
  gtk_table_set_col_spacings (GTK_TABLE (tab), 8);
  gtk_table_set_row_spacings (GTK_TABLE (tab), 4);
  gtk_table_attach (GTK_TABLE (tab), gtk_label_new ("Driver:"), 0, 1, 0, 1, GTK_FILL, GTK_FILL, 0, 0);
  gtk_table_attach (GTK_TABLE (tab), make_combo (0), 1, 2, 0, 1, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
  gtk_table_attach (GTK_TABLE (tab), gtk_label_new ("Device:"), 0, 1, 1, 2, GTK_FILL, GTK_FILL, 0, 0);
  w = make_combo (100);
  gtk_widget_set_sensitive (w, FALSE);
  gtk_table_attach (GTK_TABLE (tab), w, 1, 2, 1, 2, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
  gtk_table_attach (GTK_TABLE (tab), gtk_label_new ("Buffer size:"), 0, 1, 2, 3, GTK_FILL, GTK_FILL, 0, 0);
  gtk_table_attach (GTK_TABLE (tab), make_combo (200), 1, 2, 2, 3, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
  gtk_table_attach (GTK_TABLE (tab), gtk_label_new ("Name:"), 0, 1, 3, 4, GTK_FILL, GTK_FILL, 0, 0);
  w = gtk_entry_new ();
  gtk_entry_set_text (GTK_ENTRY (w), "Some text in an entry");
  gtk_widget_set_can_focus (w, FALSE);
  gtk_table_attach (GTK_TABLE (tab), w, 1, 2, 3, 4, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
  gtk_table_attach (GTK_TABLE (tab), gtk_label_new ("Latency:"), 0, 1, 4, 5, GTK_FILL, GTK_FILL, 0, 0);
  w = gtk_entry_new ();
  gtk_entry_set_text (GTK_ENTRY (w), "An insensitive entry");
  gtk_widget_set_sensitive (w, FALSE);
  gtk_table_attach (GTK_TABLE (tab), w, 1, 2, 4, 5, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
  gtk_table_attach (GTK_TABLE (tab), gtk_check_button_new_with_label ("Enable"), 0, 1, 5, 6, GTK_FILL, GTK_FILL, 0, 0);
  {
    GtkWidget *hb = gtk_hbox_new (TRUE, 4), *b;

    gtk_box_pack_start (GTK_BOX (hb), gtk_button_new_with_label ("Start"), TRUE, TRUE, 0);
    b = gtk_button_new_with_label ("Stop");
    gtk_widget_set_sensitive (b, FALSE);
    gtk_box_pack_start (GTK_BOX (hb), b, TRUE, TRUE, 0);
    gtk_table_attach (GTK_TABLE (tab), hb, 1, 2, 5, 6, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
  }
  gtk_box_pack_start (GTK_BOX (box), tab, FALSE, FALSE, 0);

  da = gtk_drawing_area_new ();
  g_signal_connect (da, "expose-event", G_CALLBACK (da_expose), NULL);
  gtk_box_pack_start (GTK_BOX (box), da, TRUE, TRUE, 0);
  gtk_widget_set_size_request (da, WIN_W - 12, 280);
  g_da = da;
  gtk_container_add (GTK_CONTAINER (win), box);
  return win;
}

/* ---- snapshots ------------------------------------------------------- */

static void
snap_free (Snap *s)
{
  g_free (s->px);
  s->px = NULL;
}

/* The pixels of the window: the device pixels of the back store on Wayland,
 * the logical pixels of the window read-back elsewhere. */
static gboolean
snap_take (GdkWindow *win, Snap *s)
{
  GDKWTestBackingInfo bi;
  int x, y;

  memset (s, 0, sizeof *s);
  if (t_is_wayland () && _gdk_wayland_test_backing_info (win, &bi) && bi.data)
    {
      s->w = bi.px_width;
      s->h = bi.px_height;
      s->scale120 = bi.scale120;
      s->px = g_new (guint32, (gsize) s->w * s->h);
      for (y = 0; y < s->h; y++)
        for (x = 0; x < s->w; x++)
          s->px[(gsize) y * s->w + x] = ((guint32 *) ((guchar *) bi.data + (gsize) y * bi.stride))[x] & 0xffffff;
      return TRUE;
    }
  {
    int w, h;
    TShot *sh;
    gdk_drawable_get_size (win, &w, &h);
    sh = t_capture (win, 0, 0, w, h);
    if (!sh)
      return FALSE;
    s->w = w;
    s->h = h;
    s->scale120 = 120;
    s->px = g_new (guint32, (gsize) w * h);
    for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
        s->px[(gsize) y * w + x] = t_px (sh, x, y);
    t_shot_free (sh);
    return TRUE;
  }
}

#define FRACTIONAL_AA_SLACK 16

/* Largest difference of one colour channel. */
static int
px_delta (guint32 a, guint32 b)
{
  int d = 0, i;
  for (i = 0; i < 24; i += 8)
    d = MAX (d, ABS ((int) ((a >> i) & 0xff) - (int) ((b >> i) & 0xff)));
  return d;
}

/* Differing pixels; prints the first few 32x32 blocks that differ.  At a fractional scale a redraw
 * blends the anti-aliased edge of a 1 pixel line over the older line again, so two paints of the same
 * widget differ by a few levels (4 at most seen at 1.25).  A region that was not painted differs by far
 * more, so there a difference of up to FRACTIONAL_AA_SLACK levels is not counted. */
static int
snap_diff (const char *what, const Snap *a, const Snap *b)
{
  int x, y, n = 0, shown = 0, slack = (a->scale120 % 120 || b->scale120 % 120) ? FRACTIONAL_AA_SLACK : 0;
  GHashTable *seen;

  if (a->w != b->w || a->h != b->h)
    {
      T_INFO ("%s: sizes differ %dx%d and %dx%d", what, a->w, a->h, b->w, b->h);
      return G_MAXINT;
    }
  seen = g_hash_table_new (g_direct_hash, g_direct_equal);
  for (y = 0; y < a->h; y++)
    for (x = 0; x < a->w; x++)
      if (px_delta (a->px[(gsize) y * a->w + x], b->px[(gsize) y * a->w + x]) > slack)
        {
          gpointer k = GINT_TO_POINTER (((y / 32) << 12 | (x / 32)) + 1);
          n++;
          if (!g_hash_table_contains (seen, k) && shown < 6)
            {
              g_hash_table_insert (seen, k, NULL);
              T_INFO ("%s: block at device (%d,%d) differs, %06x before, %06x after", what, x / 32 * 32,
                      y / 32 * 32, a->px[(gsize) y * a->w + x], b->px[(gsize) y * a->w + x]);
              shown++;
            }
        }
  g_hash_table_destroy (seen);
  return n;
}

/* Checks every cell of the pattern in the drawing area.  Returns the number of wrong cells. */
static int
check_pattern (const char *what, GtkWidget *toplevel, const Snap *s)
{
  int cx, cy, bad = 0, first_x = -1, first_y = -1;
  guint32 first_got = 0;
  GtkWidget *da = g_da;
  int ox = 0, oy = 0;

  gtk_widget_translate_coordinates (da, toplevel, 0, 0, &ox, &oy);
  for (cy = 0; cy * CELL + CELL <= da->allocation.height; cy++)
    for (cx = 0; cx * CELL + CELL <= da->allocation.width; cx++)
      {
        int px = GDKW_TEST_SCALE_PX (ox + cx * CELL + CELL / 2, s->scale120), py = GDKW_TEST_SCALE_PX (oy + cy * CELL + CELL / 2, s->scale120);
        guint32 got = (px < s->w && py < s->h) ? s->px[(gsize) py * s->w + px] & 0xffffff : 0xdeadbe;
        if (got != cell_color (cx, cy))
          {
            if (!bad)
              {
                first_x = cx;
                first_y = cy;
                first_got = got;
              }
            bad++;
          }
      }
  if (bad)
    T_INFO ("%s: %d pattern cells wrong, first at cell (%d,%d): %06x, wanted %06x", what, bad, first_x, first_y,
            first_got, cell_color (first_x, first_y));
  return bad;
}

/* ---- waiting --------------------------------------------------------- */

static gboolean
is_quiet (gpointer p)
{
  GDKWTestFrameInfo fi;

  if (!_gdk_wayland_test_frame_info (p, &fi))
    return TRUE;
  return !fi.commit_wanted && !fi.settle_armed && fi.state != GDKW_TEST_FRAME_UNMAPPED;
}

/* Lets redraws, frame callbacks and deferred commits finish. */
static void
quiesce (GdkWindow *win)
{
  int i;
  for (i = 0; i < 3; i++)
    {
      t_settle (80);
      if (t_is_wayland ())
        t_wait_until (is_quiet, win, 2000);
    }
}

static gboolean
committed (gpointer p)
{
  GDKWTestFrameInfo fi;
  return _gdk_wayland_test_frame_info (p, &fi) && fi.commits >= 1;
}

/* One window, one verdict. */
static void
verify (const char *what, GtkWidget *toplevel, guint want120)
{
  GdkWindow *win = toplevel->window;
  Snap s1, s2;
  int bad;

  quiesce (win);
  if (t_is_wayland ())
    {
      GDKWTestFrameInfo fi;
      GDKWTestScaleInfo si;
      GDKWTestBackingInfo bi;
      guint mism = 1;
      int lw, lh;

      gdk_drawable_get_size (win, &lw, &lh);
      T_CHECK (_gdk_wayland_test_scale_info (win, &si) && _gdk_wayland_test_backing_info (win, &bi), "%s: no scale info", what);
      T_CHECK (si.scale120 == want120, "%s: scale120 is %u, wanted %u", what, si.scale120, want120);
      T_CHECK (bi.scale120 == si.scale120, "%s: the store has scale120 %u, the surface %u", what, bi.scale120, si.scale120);
      T_CHECK (bi.px_width == GDKW_TEST_SCALE_PX (lw, si.scale120) && bi.px_height == GDKW_TEST_SCALE_PX (lh, si.scale120),
               "%s: store %dx%d does not match scale120 %u at %dx%d", what, bi.px_width, bi.px_height, si.scale120, lw, lh);
      T_CHECK (_gdk_wayland_test_frame_info (win, &fi), "%s: no frame info", what);
      T_CHECK (fi.last_attach_width == bi.px_width && fi.last_attach_height == bi.px_height,
               "%s: the last commit attached %dx%d, the store is %dx%d", what, fi.last_attach_width,
               fi.last_attach_height, bi.px_width, bi.px_height);
      if (si.scale120 % 120 == 0)
        T_CHECK (si.buffer_scale_sent == (gint) (si.scale120 / 120) && si.viewport_dest_w == -1 && si.viewport_dest_h == -1,
                 "%s: set_buffer_scale %d and destination %dx%d do not match scale120 %u", what, si.buffer_scale_sent,
                 si.viewport_dest_w, si.viewport_dest_h, si.scale120);
      else
        T_CHECK (si.has_viewport && si.buffer_scale_sent == 1 && si.viewport_dest_w == lw && si.viewport_dest_h == lh,
                 "%s: set_buffer_scale %d and destination %dx%d do not match scale120 %u at %dx%d", what,
                 si.buffer_scale_sent, si.viewport_dest_w, si.viewport_dest_h, si.scale120, lw, lh);
      T_CHECK (_gdk_wayland_test_buffer_vs_backing (win, fi.last_slot, &mism) && mism == 0,
               "%s: the last committed buffer differs from the back store in %u pixels", what, mism);
    }

  T_CHECK (snap_take (win, &s1), "%s: cannot read the window", what);
  if (!s1.px)
    return;
  bad = check_pattern (what, toplevel, &s1);
  T_CHECK (bad == 0, "%s: %d cells of the pattern are not painted", what, bad);

  /* a fresh draw at this scale: invalidate everything, redraw, compare */
  gdk_window_invalidate_rect (win, NULL, TRUE);
  quiesce (win);
  T_CHECK (snap_take (win, &s2), "%s: cannot read the window again", what);
  if (s2.px)
    {
      bad = snap_diff (what, &s1, &s2);
      T_CHECK (bad == 0, "%s: %d pixels were not painted before the full redraw", what, bad);
    }
  if (t_is_wayland ())
    {
      GDKWTestFrameInfo fi;
      guint mism = 1;
      if (_gdk_wayland_test_frame_info (win, &fi))
        T_CHECK (_gdk_wayland_test_buffer_vs_backing (win, fi.last_slot, &mism) && mism == 0,
                 "%s: after the redraw the committed buffer differs from the store in %u pixels", what, mism);
    }
  snap_free (&s1);
  snap_free (&s2);
}

/* ---- the damage invariant ---------------------------------------------- */

/* The compositor (wlroots, GPU renderers) copies only the damage of a commit
 * into the texture of the last content.  So every pixel that differs between two
 * successive commits must lie inside the DAMAGE_BUFFER rectangles sent with the
 * later one, and a commit that changes the buffer size must damage all of it.
 * A renderer that reads the whole shm buffer (pixman) hides a violation. */
#define AUDIT_MAX_RECTS 256

static void
audit_begin (GdkWindow *win)
{
  _gdk_wayland_test_wire_enable (TRUE);
  _gdk_wayland_test_audit_enable (win, TRUE);
}

static void
audit_end (const char *what, GdkWindow *win)
{
  gconstpointer surf = _gdk_wayland_test_wire_surface (win);
  GDKWTestWireEntry e, rects[AUDIT_MAX_RECTS];
  guint n_wire = _gdk_wayland_test_wire_count (NULL), i, nr = 0, k = 0, dropped = 0;
  guint n_audit = _gdk_wayland_test_audit_count (win);
  gint attached = 0;
  gboolean pre_v4 = FALSE;
  guint checked = 0, bad_commits = 0;

  _gdk_wayland_test_wire_count (&dropped);
  T_CHECK (dropped == 0, "%s: the wire log lost %u entries", what, dropped);
  for (i = 0; i < n_wire; i++)
    {
      gint w, h, pw, ph, x, y, r;
      const guint32 *px, *pp;
      guint bad = 0;
      gint fx = -1, fy = -1;

      if (!_gdk_wayland_test_wire_get (i, &e) || e.surface != surf)
        continue;
      if (e.kind == GDKW_TEST_WIRE_DAMAGE)
        pre_v4 = TRUE;
      else if (e.kind == GDKW_TEST_WIRE_DAMAGE_BUFFER)
        {
          if (nr < AUDIT_MAX_RECTS)
            rects[nr++] = e;
          else
            nr = AUDIT_MAX_RECTS + 1;       /* too many to judge */
        }
      else if (e.kind == GDKW_TEST_WIRE_ATTACH)
        attached = e.a;
      if (e.kind != GDKW_TEST_WIRE_COMMIT)
        continue;
      if (attached && k < n_audit && k > 0 && nr <= AUDIT_MAX_RECTS && !pre_v4 &&
          _gdk_wayland_test_audit_get (win, k, &w, &h, &px) &&
          _gdk_wayland_test_audit_get (win, k - 1, &pw, &ph, &pp))
        {
          gboolean resized = (w != pw || h != ph), full = FALSE;

          for (r = 0; r < (gint) nr; r++)
            full |= rects[r].a <= 0 && rects[r].b <= 0 && rects[r].a + rects[r].c >= w && rects[r].b + rects[r].d >= h;
          for (y = 0; y < h && !(resized && full); y++)
            {
              const GDKWTestWireEntry *row[AUDIT_MAX_RECTS];
              gint nrow = 0;

              if (!resized && memcmp (px + (gsize) y * w, pp + (gsize) y * pw, (gsize) w * 4) == 0)
                continue;               /* an unchanged row, the common case (valgrind is slow) */
              for (r = 0; r < (gint) nr; r++)
                if (y >= rects[r].b && y < rects[r].b + rects[r].d)
                  row[nrow++] = &rects[r];
              for (x = 0; x < w; x++)
                {
                  gboolean in = FALSE;

                  if (!resized && px[(gsize) y * w + x] == pp[(gsize) y * pw + x])
                    continue;
                  for (r = 0; r < nrow && !in; r++)
                    in = x >= row[r]->a && x < row[r]->a + row[r]->c;
                  if (!in && bad++ == 0)
                    {
                      fx = x;
                      fy = y;
                    }
                }
            }
          checked++;
          if (bad)
            {
              bad_commits++;
              T_CHECK (0, "%s: commit %u (%dx%d after %dx%d, %u damage rects) changed %u pixels outside the damage, first at %d,%d",
                       what, k, w, h, pw, ph, nr, bad, fx, fy);
            }
        }
      if (attached)
        k++;
      nr = 0;
    }
  T_CHECK (k == n_audit, "%s: the wire log has %u commits, the audit has %u", what, k, n_audit);
  T_INFO ("%s: damage invariant checked on %u commits, %u violated", what, checked, bad_commits);
  _gdk_wayland_test_audit_enable (win, FALSE);
  _gdk_wayland_test_wire_enable (FALSE);
}

/* ---- the changes ------------------------------------------------------- */

static guint out_f1, out_f2; /* fake outputs of scale 1 and 2 */

/* What sway sends when a mapped window is placed on another output: enter, leave,
 * wp_fractional_scale.preferred_scale, wl_surface.preferred_buffer_scale. */
static void
deliver (GdkWindow *win, guint scale120)
{
  guint to = scale120 > 120 ? out_f2 : out_f1, from = scale120 > 120 ? out_f1 : out_f2;

  _gdk_wayland_test_surface_enter (win, to);
  _gdk_wayland_test_surface_leave (win, from);
  _gdk_wayland_test_preferred_fractional (win, scale120);
  _gdk_wayland_test_preferred_buffer_scale (win, (scale120 + 119) / 120);
}

typedef enum { V_IDLE, V_FRAME_HELD, V_BUFFER_HELD, V_CONFIGURE, V_IN_EXPOSE, V_N } Variant;

static const char *variant_name[] = { "idle", "frame-held", "buffer-held", "configure", "in-expose" };

static GdkWindow *g_flip_win;
static guint g_flip_to;

static void
flip_now (void)
{
  deliver (g_flip_win, g_flip_to);
}

static void
redraw (GtkWidget *win)
{
  gtk_widget_queue_draw (win);
  gdk_window_process_all_updates ();
}

static void
release_all (GdkWindow *win)
{
  guint i, n = _gdk_wayland_test_buffer_count (win);

  for (i = 0; i < n; i++)
    _gdk_wayland_test_buffer_release (win, i);
}

static void
run_case (guint from, guint to, Variant v)
{
  GdkDisplay *d = gdk_display_get_default ();
  GtkWidget *win = make_window (v == V_CONFIGURE);
  GDKWTestScaleInfo si;
  char *what = g_strdup_printf ("%u to %u, %s", from, to, variant_name[v]);
  /* the audit costs about 10 s per case under valgrind: three of the five variants keep T0.17 inside its limit */
  gboolean do_audit = v == V_IDLE || v == V_FRAME_HELD || v == V_CONFIGURE;
  int i;

  g_print ("%s: case %s\n", t_name, what);
  gtk_widget_show_all (win);
  gdk_display_sync (d);
  T_CHECK (t_wait_until (committed, win->window, 2000), "%s: no first commit", what);
  quiesce (win->window);          /* the real events of a compositor come first, ours override them */
  t_settle (150);
  deliver (win->window, from);
  verify ("settled", win, from);
  if (do_audit)
    {
      audit_begin (win->window);
      gdk_window_invalidate_rect (win->window, NULL, TRUE);   /* the baseline commit of the audit */
      quiesce (win->window);
      T_CHECK (_gdk_wayland_test_audit_count (win->window) >= 1, "%s: no baseline commit for the audit", what);
    }

  g_flip_win = win->window;
  g_flip_to = to;
  switch (v)
    {
    case V_IDLE:
      deliver (win->window, to);
      break;
    case V_FRAME_HELD:
      _gdk_wayland_test_frame_mode (d, GDKW_TEST_FRAME_MODE_HOLD);
      redraw (win);
      gdk_display_sync (d);
      t_settle (60);
      redraw (win);                  /* the callback is withheld: a commit is wanted */
      deliver (win->window, to);
      t_settle (150);
      _gdk_wayland_test_frame_mode (d, GDKW_TEST_FRAME_MODE_NORMAL);
      while (_gdk_wayland_test_frame_release_held (win->window))
        ;
      _gdk_wayland_test_frame_fire (win->window);
      break;
    case V_BUFFER_HELD:
      _gdk_wayland_test_buffer_mode (d, GDKW_TEST_BUFFER_MODE_HOLD);
      for (i = 0; i < 3; i++)
        {
          redraw (win);
          t_settle (60);
        }
      deliver (win->window, to);
      t_settle (150);
      _gdk_wayland_test_buffer_mode (d, GDKW_TEST_BUFFER_MODE_NORMAL);
      release_all (win->window);
      break;
    case V_CONFIGURE:
      gtk_window_resize (GTK_WINDOW (win), WIN_W + 64, WIN_H + 40);
      deliver (win->window, to);
      break;
    case V_IN_EXPOSE:
      g_expose_hook = flip_now;
      redraw (win);
      break;
    default:
      break;
    }
  _gdk_wayland_test_scale_info (win->window, &si);
  T_INFO ("%s: after the change scale120 %u, %u changes", what, si.scale120, si.scale_changes);
  verify (what, win, to);
  if (do_audit)
    audit_end (what, win->window);
  g_expose_hook = NULL;
  gtk_widget_destroy (win);
  t_settle (80);
  g_free (what);
}

int
main (int argc, char **argv)
{
  static const guint pairs[][2] = { { 120, 180 }, { 180, 120 }, { 180, 150 }, { 150, 240 }, { 240, 120 }, { 120, 240 } };
  GdkDisplay *d;
  guint p;
  int v;

  t_begin ("T0.17", &argc, &argv);
  d = gdk_display_get_default ();
  g_object_set (gtk_settings_get_default (), "gtk-cursor-blink", FALSE, NULL);

  if (!t_is_wayland ())
    {
      GtkWidget *win = make_window (FALSE);
      gtk_widget_show_all (win);
      verify ("plain window", win, 120);
      gtk_widget_destroy (win);
      T_INFO ("no Wayland: the scale changes are skipped");
      return t_finish ();
    }

  /* two fake outputs for enter and leave; the fractional path needs the viewport only */
  _gdk_wayland_test_output_add (d, 5000, 0, 800, 600, 1, 0, &out_f1);
  _gdk_wayland_test_output_add (d, 6000, 0, 1600, 1200, 2, 0, &out_f2);
  _gdk_wayland_test_fractional_force (d, TRUE);

  for (p = 0; p < G_N_ELEMENTS (pairs); p++)
    for (v = 0; v < V_N; v++)
      run_case (pairs[p][0], pairs[p][1], v);

  _gdk_wayland_test_fractional_force (d, FALSE);
  return t_finish ();
}
