/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * banyan-thumbnailer (docs/interface.md, "Thumbnails") on pictures made here: turned as the camera was held, in every
 * kind of colour a JPEG has, tiny and very long ones; no larger than asked for and than the picture; with little memory
 * for a photo; and files that are damaged in every way a random number finds, which end it with 1 and never with a
 * signal or a word of the sanitizers. Made of libjpeg and read with libpng.
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <glib/gstdio.h>
#include <jpeglib.h>
#include <png.h>

static char *dir, *in, *out;
static long peak_kb; /* the largest program that has run */

/* The picture of all tests: its quarters are red, green, blue and grey, from left to right and downwards. */
static const guint8 quarters[4][3] = { { 220, 30, 30 }, { 30, 200, 30 }, { 30, 30, 220 }, { 128, 128, 128 } };

typedef struct
{
  int width;
  int height;
  J_COLOR_SPACE colors; /* JCS_RGB, JCS_GRAYSCALE, JCS_CMYK */
  gboolean ink_is_dark; /* of JCS_CMYK: 255 is all the ink, and nobody says "Adobe" */
  gboolean progressive;
  int orientation; /* 0: nothing is said */
  gboolean big;    /* the numbers in what is said of it */
} Kind;

static void
add_exif (struct jpeg_compress_struct *info, int orientation, gboolean big)
{
  guint8 little_one[] = "Exif\0\0II*\0\x08\0\0\0\x02\0"
                        "\x0f\x01\x02\0\x04\0\0\0abc\0"
                        "\x12\x01\x03\0\x01\0\0\0?\0\0\0";
  guint8 big_one[] = "Exif\0\0MM\0*\0\0\0\x08\0\x02"
                     "\x01\x0f\0\x02\0\0\0\x04" "abc\0"
                     "\x01\x12\0\x03\0\0\0\x01\0?\0\0";

  *(guint8 *) memchr (big ? big_one : little_one, '?', sizeof big_one) = (guint8) orientation;
  jpeg_write_marker (info, JPEG_APP0 + 1, big ? big_one : little_one, sizeof big_one - 1);
}

static void
jpeg_new (const Kind *kind)
{
  struct jpeg_compress_struct info;
  struct jpeg_error_mgr errors;
  int n = kind->colors == JCS_GRAYSCALE ? 1 : kind->colors == JCS_CMYK ? 4 : 3;
  g_autofree guint8 *row = g_malloc ((gsize) kind->width * (gsize) n);
  FILE *file = fopen (in, "wb");

  info.err = jpeg_std_error (&errors);
  jpeg_create_compress (&info);
  jpeg_stdio_dest (&info, file);
  info.image_width = (JDIMENSION) kind->width;
  info.image_height = (JDIMENSION) kind->height;
  info.input_components = n;
  info.in_color_space = kind->colors;
  jpeg_set_defaults (&info);
  jpeg_set_quality (&info, 90, TRUE);
  if (kind->progressive)
    jpeg_simple_progression (&info);
  if (kind->colors == JCS_CMYK)
    info.write_Adobe_marker = !kind->ink_is_dark;
  jpeg_start_compress (&info, TRUE);
  if (kind->orientation != 0)
    add_exif (&info, kind->orientation, kind->big);
  for (int y = 0; y < kind->height; y++)
    {
      JSAMPROW rows[] = { row };

      for (int x = 0; x < kind->width; x++)
        {
          const guint8 *color = quarters[(y * 2 / kind->height) * 2 + x * 2 / kind->width];
          guint8 *to = row + (gsize) x * (gsize) n;

          if (kind->colors == JCS_GRAYSCALE)
            to[0] = color[0];
          else
            for (int i = 0; i < 3; i++)
              to[i] = kind->ink_is_dark ? 255 - color[i] : color[i];
          if (kind->colors == JCS_CMYK)
            to[3] = kind->ink_is_dark ? 0 : 255;
        }
      jpeg_write_scanlines (&info, rows, 1);
    }
  jpeg_finish_compress (&info);
  jpeg_destroy_compress (&info);
  fclose (file);
}

/* What the program ends with; it has made OUT or nothing. */
static int
thumbnail (const char *size)
{
  const char *argv[] = { g_getenv ("THUMBNAILER"), in, out, size, NULL };
  g_autoptr (GError) error = NULL;
  struct rusage usage;
  int status;
  GPid pid;

  g_unlink (out);
  g_spawn_async (NULL, (char **) argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &pid, &error);
  g_assert_no_error (error);
  g_assert_cmpint (wait4 (pid, &status, 0, &usage), ==, pid);
  peak_kb = usage.ru_maxrss;
  if (!WIFEXITED (status))
    g_error ("the thumbnailer ended with signal %d", WTERMSIG (status));
  g_assert_true (g_file_test (out, G_FILE_TEST_EXISTS) == (WEXITSTATUS (status) == 0));
  return WEXITSTATUS (status);
}

static png_bytep
png_open (png_image *image)
{
  png_bytep pixels;

  memset (image, 0, sizeof *image);
  image->version = PNG_IMAGE_VERSION;
  g_assert_cmpint (png_image_begin_read_from_file (image, out), !=, 0);
  image->format = PNG_FORMAT_RGB;
  pixels = g_malloc (PNG_IMAGE_SIZE (*image));
  g_assert_cmpint (png_image_finish_read (image, NULL, pixels, 0, NULL), !=, 0);
  return pixels;
}

/* The thumbnail is WIDTH by HEIGHT, and its quarters are those of the numbers in ORDER. */
static void
assert_quarters (guint width, guint height, const char *order)
{
  png_image image;
  g_autofree png_bytep pixels = png_open (&image);

  g_assert_cmpuint (image.width, ==, width);
  g_assert_cmpuint (image.height, ==, height);
  for (guint i = 0; i < 4; i++)
    {
      const guint8 *color = quarters[order[i] - '1'];
      const guint8 *there = pixels + ((height / 4 + i / 2 * (height / 2)) * width + width / 4 + i % 2 * (width / 2)) * 3;

      for (guint j = 0; j < 3; j++)
        if (ABS (there[j] - color[j]) > 12)
          g_error ("quarter %u is %d %d %d, not %d %d %d", i, there[0], there[1], there[2], color[0], color[1], color[2]);
    }
}

static void
test_turned (void)
{
  /* Where the quarters are once it is turned back, for each way a camera can be held. */
  static const char *const orders[] = { "1234", "1234", "2143", "4321", "3412", "1324", "3142", "4231", "2413", "1234" };

  for (int i = 0; i < 10; i++)
    for (int big = 0; big < 2; big++)
      {
        gboolean lies = i >= 5 && i <= 8;

        jpeg_new (&(Kind) { .width = 800, .height = 600, .colors = JCS_RGB, .orientation = i, .big = big });
        g_assert_cmpint (thumbnail ("256"), ==, 0);
        assert_quarters (lies ? 192 : 256, lies ? 256 : 192, orders[i]);
      }
}

static void
test_colors (void)
{
  png_image image;
  g_autofree png_bytep pixels = NULL;

  jpeg_new (&(Kind) { .width = 1000, .height = 1000, .colors = JCS_CMYK });
  g_assert_cmpint (thumbnail ("128"), ==, 0);
  assert_quarters (128, 128, "1234");
  jpeg_new (&(Kind) { .width = 1000, .height = 1000, .colors = JCS_CMYK, .ink_is_dark = TRUE });
  g_assert_cmpint (thumbnail ("128"), ==, 0);
  assert_quarters (128, 128, "1234");
  jpeg_new (&(Kind) { .width = 1000, .height = 700, .colors = JCS_RGB, .progressive = TRUE });
  g_assert_cmpint (thumbnail ("128"), ==, 0);
  assert_quarters (128, 89, "1234");
  jpeg_new (&(Kind) { .width = 300, .height = 300, .colors = JCS_GRAYSCALE });
  g_assert_cmpint (thumbnail ("128"), ==, 0);
  pixels = png_open (&image);
  g_assert_cmpint (ABS (pixels[0] - 220), <, 5);
  g_assert_cmpint (pixels[0], ==, pixels[1]);
  g_assert_cmpint (pixels[0], ==, pixels[2]);
}

static void
test_sizes (void)
{
  static const struct
  {
    int width, height;
    const char *size;
    guint there_width, there_height;
  } sizes[] = {
    { 1, 1, "128", 1, 1 },         { 100, 60, "128", 100, 60 },    { 128, 128, "128", 128, 128 }, { 129, 128, "128", 128, 127 },
    { 1, 60000, "256", 1, 256 },   { 60000, 1, "256", 256, 1 },    { 1023, 1025, "1024", 1022, 1024 },
    { 4000, 3000, "512", 512, 384 }, { 1800, 1799, "1", 1, 1 },     { 4000, 3000, "2560", 2560, 1920 }, { 2000, 1500, "2376", 2000, 1500 },
  };

  for (guint i = 0; i < G_N_ELEMENTS (sizes); i++)
    {
      png_image image;

      jpeg_new (&(Kind) { .width = sizes[i].width, .height = sizes[i].height, .colors = JCS_RGB });
      g_assert_cmpint (thumbnail (sizes[i].size), ==, 0);
      g_free (png_open (&image));
      g_assert_cmpuint (image.width, ==, sizes[i].there_width);
      g_assert_cmpuint (image.height, ==, sizes[i].there_height);
    }
}

static void
test_memory (void)
{
#ifdef __SANITIZE_ADDRESS__
  g_test_skip ("the sanitizers take more than the program");
#else
  jpeg_new (&(Kind) { .width = 4000, .height = 3000, .colors = JCS_RGB, .orientation = 6 });
  g_assert_cmpint (thumbnail ("256"), ==, 0);
  g_test_message ("%ld KiB for 12 megapixels", peak_kb);
  g_assert_cmpint (peak_kb, <, 16 * 1024);
  /* The picture itself twice, as it lies and turned. */
  g_assert_cmpint (thumbnail ("2560"), ==, 0);
  g_test_message ("%ld KiB for a large one", peak_kb);
  g_assert_cmpint (peak_kb, <, 40 * 1024);
#endif
}

static void
test_refused (void)
{
  g_autofree char *text = NULL;
  gsize length;

  g_assert_true (g_file_set_contents (in, "", 0, NULL));
  g_assert_cmpint (thumbnail ("128"), ==, 1);
  g_assert_true (g_file_set_contents (in, "\x89PNG\r\n\x1a\n and more", -1, NULL));
  g_assert_cmpint (thumbnail ("128"), ==, 1);
  jpeg_new (&(Kind) { .width = 400, .height = 300, .colors = JCS_RGB });
  g_assert_cmpint (thumbnail ("0"), ==, 2);
  g_assert_cmpint (thumbnail ("2561"), ==, 2);
  g_assert_cmpint (thumbnail ("12x"), ==, 2);
  g_assert_cmpint (thumbnail (""), ==, 2);
  /* Of one that was cut off there is what came. */
  g_assert_true (g_file_get_contents (in, &text, &length, NULL));
  g_assert_true (g_file_set_contents (in, text, (gssize) length * 2 / 3, NULL));
  g_assert_cmpint (thumbnail ("128"), ==, 0);
  g_assert_true (g_file_set_contents (in, text, 100, NULL));
  g_assert_cmpint (thumbnail ("128"), ==, 1);
  g_unlink (in);
  g_assert_cmpint (thumbnail ("128"), ==, 1);
}

/* Bytes of it are changed, taken out, doubled. */
static void
test_damaged (void)
{
  g_autoptr (GRand) rand = g_rand_new_with_seed ((guint32) g_test_rand_int ());
  guint n_made = 0;

  for (guint round = 0; round < 400; round++)
    {
      g_autofree char *text = NULL;
      g_autoptr (GByteArray) bytes = g_byte_array_new ();
      gsize length;
      int status;

      if (round % 40 == 0)
        jpeg_new (&(Kind) { .width = 60 + (int) round, .height = 90, .colors = round % 3 == 0 ? JCS_CMYK : JCS_RGB,
                            .progressive = round % 80 == 0, .orientation = 6, .big = round % 120 == 0 });
      g_assert_true (g_file_get_contents (in, &text, &length, NULL));
      g_byte_array_append (bytes, (const guint8 *) text, (guint) length);
      for (int i = g_rand_int_range (rand, 1, 6); i > 0; i--)
        {
          /* Most of what can go wrong is said at the beginning. */
          guint most = g_rand_boolean (rand) ? MIN (bytes->len, 700) : bytes->len;
          guint at = (guint) g_rand_int_range (rand, 2, (gint32) most), n = (guint) g_rand_int_range (rand, 1, 20);

          switch (g_rand_int_range (rand, 0, 4))
            {
            case 0:
              g_byte_array_remove_range (bytes, at, MIN (bytes->len - at, n));
              break;
            case 1:
              bytes->data[at] = 0xff;
              break;
            default:
              bytes->data[at] = (guint8) g_rand_int (rand);
              break;
            }
        }
      g_assert_true (g_file_set_contents (in, (const char *) bytes->data, (gssize) bytes->len, NULL));
      status = thumbnail ("128");
      if (status > 1)
        {
          g_autofree char *kept = g_strdup_printf ("/tmp/banyan-damaged-%u.jpg", round);

          g_file_set_contents (kept, (const char *) bytes->data, (gssize) bytes->len, NULL);
          g_error ("exit %d on %s", status, kept);
        }
      n_made += status == 0;
      g_assert_true (g_file_set_contents (in, text, (gssize) length, NULL));
    }
  g_test_message ("%u of 400 made", n_made);
  /* Both ends are met. */
  g_assert_cmpuint (n_made, >, 40);
  g_assert_cmpuint (n_made, <, 380);
}

int
main (int argc, char **argv)
{
  int status;

  if (g_getenv ("THUMBNAILER") == NULL)
    {
      g_printerr ("test-jpeg: THUMBNAILER is to be the program\n");
      return 2;
    }
  dir = g_dir_make_tmp ("banyan-jpeg.XXXXXX", NULL);
  in = g_build_filename (dir, "in.jpg", NULL);
  out = g_build_filename (dir, "out.png", NULL);
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/jpeg/turned", test_turned);
  g_test_add_func ("/jpeg/colors", test_colors);
  g_test_add_func ("/jpeg/sizes", test_sizes);
  g_test_add_func ("/jpeg/memory", test_memory);
  g_test_add_func ("/jpeg/refused", test_refused);
  g_test_add_func ("/jpeg/damaged", test_damaged);
  status = g_test_run ();
  g_unlink (in);
  g_unlink (out);
  g_rmdir (dir);
  return status;
}
