/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * banyan-thumbnailer INPUT OUTPUT SIZE: a PNG of the JPEG picture INPUT, no longer or wider than SIZE pixels, never
 * larger than the picture. The thumbnailer of banyan.thumbnailer, for Banyan and any other program that goes by such
 * files. Exit status: 0 made, 1 not a picture that can be read, 2 a wrong call.
 *
 * A photo has many times the pixels of a thumbnail. The decoder is told to give it scaled down by up to eight, which
 * it does while it decodes, and the rest is averaged row by row: so a photo of 12 megapixels takes a few MiB, where
 * the whole of it would take 36, and a third of the time. Only a progressive one is in memory as a whole, as the
 * decoder needs it.
 *
 * INPUT may be anything. What is wrong with it ends the program and no more: it runs for one file, and Banyan has it
 * in a sandbox. It sets itself limits of memory and time for those who have not.
 */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#include <jpeglib.h>
#include <png.h>

#define MOST_MEMORY (512UL * 1024 * 1024)
#define MOST_SECONDS 15
#define SIDE_MAX 2560
/* Up to this side it is a thumbnail, which is kept. */
#define SIDE_KEPT 1024

typedef struct
{
  struct jpeg_error_mgr base;
  jmp_buf end;
} Errors;

typedef struct
{
  unsigned char *pixels; /* three bytes each, red first */
  unsigned width;
  unsigned height;
} Picture;

static void
fail (j_common_ptr info)
{
  longjmp (((Errors *) info->err)->end, 1);
}

static void
say_nothing (j_common_ptr info, int level)
{
}

static unsigned
number_16 (const unsigned char *data, int big)
{
  return big ? (unsigned) data[0] << 8 | data[1] : (unsigned) data[1] << 8 | data[0];
}

static unsigned
number_32 (const unsigned char *data, int big)
{
  return big ? number_16 (data, big) << 16 | number_16 (data + 2, big) : number_16 (data + 2, big) << 16 | number_16 (data, big);
}

/* How the camera was held, 1 to 8 as Exif counts it; 1, upright, when nothing is said that makes sense. */
static int
orientation_of (const struct jpeg_decompress_struct *info)
{
  for (jpeg_saved_marker_ptr marker = info->marker_list; marker != NULL; marker = marker->next)
    {
      const unsigned char *tiff = marker->data + 6;
      size_t length = marker->data_length, at;
      unsigned n;
      int big;

      if (marker->marker != JPEG_APP0 + 1 || length < 6 + 8 + 2 || memcmp (marker->data, "Exif\0\0", 6) != 0)
        continue;
      length -= 6;
      big = tiff[0] == 'M';
      if (memcmp (tiff, big ? "MM" : "II", 2) != 0 || number_16 (tiff + 2, big) != 42)
        continue;
      at = number_32 (tiff + 4, big);
      if (at > length - 2)
        continue;
      n = number_16 (tiff + at, big);
      at += 2;
      for (; n > 0 && length - at >= 12; n--, at += 12)
        if (number_16 (tiff + at, big) == 0x0112 && number_16 (tiff + at + 2, big) == 3)
          {
            unsigned value = number_16 (tiff + at + 8, big);

            return value >= 1 && value <= 8 ? (int) value : 1;
          }
    }
  return 1;
}

/* One row of the decoder, as many bytes a pixel as it gives, becomes red, green and blue in place. */
static void
row_to_rgb (unsigned char *row, unsigned width, int inverted)
{
  for (unsigned x = 0; x < width; x++)
    {
      const unsigned char *from = row + (size_t) x * 4;
      unsigned black = inverted ? from[3] : 255U - from[3];

      for (int i = 0; i < 3; i++)
        row[(size_t) x * 3 + (size_t) i] = (unsigned char) ((inverted ? from[i] : 255U - from[i]) * black / 255);
    }
}

/* What the picture in FILE is, no larger than SIZE and not yet turned; its pixels are NULL when it cannot be read. */
static Picture
picture_read (FILE *file, unsigned size, int *orientation)
{
  struct jpeg_decompress_struct info;
  Errors errors;
  /* They outlive the jump back from an error. */
  unsigned char *volatile kept_pixels = NULL, *volatile kept_row = NULL;
  unsigned *volatile kept_sums = NULL;
  Picture picture = { NULL, 0, 0 };

  info.err = jpeg_std_error (&errors.base);
  errors.base.error_exit = fail;
  errors.base.emit_message = say_nothing;
  if (setjmp (errors.end) != 0)
    {
      jpeg_destroy_decompress (&info);
      free (kept_row);
      free (kept_sums);
      free (kept_pixels);
      return (Picture) { NULL, 0, 0 };
    }
  jpeg_create_decompress (&info);
  jpeg_stdio_src (&info, file);
  jpeg_save_markers (&info, JPEG_APP0 + 1, 0xffff);
  jpeg_read_header (&info, TRUE);
  *orientation = orientation_of (&info);

  {
    unsigned longer = info.image_width > info.image_height ? info.image_width : info.image_height;
    unsigned side = longer < size ? longer : size;
    int four = info.jpeg_color_space == JCS_CMYK || info.jpeg_color_space == JCS_YCCK;
    unsigned char *pixels, *row;
    unsigned done = 0, *sums;

    picture.width = (unsigned) ((uint64_t) info.image_width * side / longer);
    picture.height = (unsigned) ((uint64_t) info.image_height * side / longer);
    picture.width = picture.width > 0 ? picture.width : 1;
    picture.height = picture.height > 0 ? picture.height : 1;
    info.scale_denom = 8;
    for (info.scale_num = 1; info.scale_num < 8 && (uint64_t) longer * info.scale_num / 8 < side; info.scale_num++)
      ;
    info.out_color_space = four ? JCS_CMYK : JCS_RGB;
    info.do_fancy_upsampling = FALSE;
    jpeg_start_decompress (&info);

    kept_row = row = malloc ((size_t) info.output_width * 4);
    kept_sums = sums = calloc ((size_t) picture.width * 4, sizeof *sums);
    kept_pixels = pixels = malloc ((size_t) picture.width * picture.height * 3);
    if (row == NULL || sums == NULL || pixels == NULL || info.output_width < picture.width || info.output_height < picture.height)
      fail ((j_common_ptr) &info);
    while (info.output_scanline < info.output_height)
      {
        unsigned y = info.output_scanline;
        JSAMPROW rows[] = { row };
        int last;

        jpeg_read_scanlines (&info, rows, 1);
        if (four)
          row_to_rgb (row, info.output_width, info.saw_Adobe_marker);
        for (unsigned x = 0; x < info.output_width; x++)
          {
            unsigned *sum = sums + (uint64_t) x * picture.width / info.output_width * 4;

            sum[0] += row[(size_t) x * 3];
            sum[1] += row[(size_t) x * 3 + 1];
            sum[2] += row[(size_t) x * 3 + 2];
            sum[3]++;
          }
        last = info.output_scanline == info.output_height;
        if (!last && (uint64_t) (y + 1) * picture.height / info.output_height == done)
          continue;
        for (unsigned x = 0; x < picture.width; x++)
          for (int i = 0; i < 3; i++)
            pixels[((size_t) done * picture.width + x) * 3 + (size_t) i]
                = (unsigned char) ((sums[x * 4 + (unsigned) i] + sums[x * 4 + 3] / 2) / sums[x * 4 + 3]);
        memset (sums, 0, (size_t) picture.width * 4 * sizeof *sums);
        done++;
      }
  }
  jpeg_finish_decompress (&info);
  jpeg_destroy_decompress (&info);
  free (kept_row);
  free (kept_sums);
  picture.pixels = kept_pixels;
  return picture;
}

/* PICTURE as it was seen by whoever held the camera. */
static Picture
picture_turn (Picture picture, int orientation)
{
  int lies = orientation >= 5;
  /* Of the picture as it is: whether its columns and its rows are counted from the other end. */
  int from_right = orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8;
  int from_below = orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7;
  Picture turned = { NULL, lies ? picture.height : picture.width, lies ? picture.width : picture.height };

  if (orientation == 1)
    return picture;
  turned.pixels = malloc ((size_t) turned.width * turned.height * 3);
  for (unsigned y = 0; turned.pixels != NULL && y < turned.height; y++)
    for (unsigned x = 0; x < turned.width; x++)
      {
        unsigned column = lies ? y : x, line = lies ? x : y;

        column = from_right ? picture.width - 1 - column : column;
        line = from_below ? picture.height - 1 - line : line;
        memcpy (turned.pixels + ((size_t) y * turned.width + x) * 3, picture.pixels + ((size_t) line * picture.width + column) * 3, 3);
      }
  free (picture.pixels);
  return turned;
}

static int
picture_write (const Picture *picture, const char *path)
{
  png_structp png = png_create_write_struct (PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
  png_infop info = png != NULL ? png_create_info_struct (png) : NULL;
  FILE *file = fopen (path, "wb");
  int done = 0;

  if (info != NULL && file != NULL && setjmp (png_jmpbuf (png)) == 0)
    {
      png_init_io (png, file);
      png_set_IHDR (png, info, picture->width, picture->height, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
                    PNG_FILTER_TYPE_DEFAULT);
      png_set_sRGB (png, info, PNG_sRGB_INTENT_PERCEPTUAL);
      /* The user waits for a large one, which is shown and not kept: to compress it takes three times as long as all the rest. */
      if (picture->width > SIDE_KEPT || picture->height > SIDE_KEPT)
        {
          png_set_compression_level (png, 0);
          png_set_filter (png, PNG_FILTER_TYPE_BASE, PNG_FILTER_NONE);
        }
      png_write_info (png, info);
      for (unsigned y = 0; y < picture->height; y++)
        png_write_row (png, picture->pixels + (size_t) y * picture->width * 3);
      png_write_end (png, info);
      done = 1;
    }
  png_destroy_write_struct (&png, &info);
  return file != NULL && fclose (file) == 0 && done;
}

static void
set_limit (int what, rlim_t most)
{
  struct rlimit limit;

  if (getrlimit (what, &limit) != 0 || (limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur <= most))
    return;
  limit.rlim_cur = most;
  setrlimit (what, &limit);
}

int
main (int argc, char **argv)
{
  char *end = NULL;
  unsigned long size = argc == 4 ? strtoul (argv[3], &end, 10) : 0;
  int orientation = 1;
  Picture picture;
  FILE *file;

  if (size < 1 || size > SIDE_MAX || *end != '\0')
    {
      fprintf (stderr, "banyan-thumbnailer: usage: banyan-thumbnailer INPUT OUTPUT SIZE (1 to %d)\n", SIDE_MAX);
      return 2;
    }
#ifndef __SANITIZE_ADDRESS__ /* which takes terabytes of addresses for itself */
  set_limit (RLIMIT_AS, MOST_MEMORY);
#endif
  set_limit (RLIMIT_CPU, MOST_SECONDS);
  set_limit (RLIMIT_CORE, 0);
  file = fopen (argv[1], "rb");
  if (file == NULL)
    {
      perror ("banyan-thumbnailer");
      return 1;
    }
  picture = picture_read (file, (unsigned) size, &orientation);
  fclose (file);
  if (picture.pixels != NULL)
    picture = picture_turn (picture, orientation);
  if (picture.pixels == NULL || !picture_write (&picture, argv[2]))
    {
      fprintf (stderr, "banyan-thumbnailer: no thumbnail of this file\n");
      free (picture.pixels);
      return 1;
    }
  free (picture.pixels);
  return 0;
}
