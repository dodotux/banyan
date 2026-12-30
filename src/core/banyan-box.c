/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A program that looks into a file for us, thumbnailers (banyan-thumb-queue.c) and preview plugins (banyan-provider.c): which one, as files
 * among the data of the system say, and in a sandbox (bwrap), for the file may be anybody's and get the better of it. It has no net,
 * nothing of the user but that one file, to read, and nothing to write to but some memory, which goes with it. What it
 * gives out is as foreign as the file.
 */
#include "banyan-box.h"

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

/* What one of its processes may take of memory of its own, so that no picture takes all there is: enough for a film of 4K
 * with sixteen threads at it. Not counted by addresses, of which a film takes three times as many. */
#define MOST_MEMORY (1280UL * 1024 * 1024)
/* And how large a file may be, for some hold the whole picture in one that is memory: enough for a hundred million
 * pixels, whatever is in them. */
#define MOST_FILE (640UL * 1024 * 1024)
/* What a plugin and all that it has begun may take together, the pages it has handed over and other memory that is shared too: that is not of its
 * own, and no limit of a process counts it. And how many threads it may have. */
#define MOST_TOGETHER "MemoryMax=1G"
#define MOST_TASKS "TasksMax=256"
/* So systemd calls it. Without a name it writes the whole command into its journal, and with that which documents the user has looked at. */
#define HELD_NAME "--description=A document in the preview of Banyan"
/* While systemd makes room for it, for some ms, it is not killed: the room would stay, with nobody in it. It is looked at so often, and so many times at most. */
#define HOLDER "systemd-run"
#define HOLDER_MSEC 5
#define HOLDER_LOOKS 400
/* Its folder for temporary files is memory too, and so is the one for the thumbnail; in bytes. */
#define MOST_TEMPORARY "268435456"
#define MOST_MADE "67108864"
/* Where the sandbox has the file and what is made of it. */
#define INSIDE "/run/thumb"

/* Which program */

/* What the file at PATH says, under GROUP. */
static void
programs_add (GHashTable *programs, const char *path, const char *group)
{
  g_autoptr (GKeyFile) file = g_key_file_new ();
  g_autofree char *try = NULL, *command = NULL, *found = NULL;
  g_auto (GStrv) types = NULL, words = NULL;

  if (!g_key_file_load_from_file (file, path, G_KEY_FILE_NONE, NULL))
    return;
  try = g_key_file_get_string (file, group, "TryExec", NULL);
  command = g_key_file_get_string (file, group, "Exec", NULL);
  types = g_key_file_get_string_list (file, group, "MimeType", NULL, NULL);
  if (command == NULL || types == NULL || !g_shell_parse_argv (command, NULL, &words, NULL))
    return;
  /* The sandbox has no PATH of the user's. */
  found = g_find_program_in_path (words[0]);
  if (found == NULL)
    return;
  g_free (words[0]);
  words[0] = g_steal_pointer (&found);
  if (try != NULL && (found = g_find_program_in_path (try)) == NULL)
    return;
  for (guint i = 0; types[i] != NULL; i++)
    if (types[i][0] != '\0' && !g_hash_table_contains (programs, types[i]))
      g_hash_table_insert (programs, g_strdup (types[i]), g_strdupv (words));
}

static int
compare_names (gconstpointer a, gconstpointer b)
{
  return strcmp (*(const char *const *) a, *(const char *const *) b);
}

/* What takes a type of files, by its name: the words of its command (GStrv); as the files say that are called *ENDING and are in FOLDER of
 * the data folders of the user and of the system, under GROUP. A file hides those of the same name in the folders after its
 * own; of two that take a type the one whose name comes first does. In any thread. */
GHashTable *
banyan_box_read_programs (const char *folder, const char *ending, const char *group)
{
  GHashTable *programs = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_strfreev);
  g_autoptr (GPtrArray) dirs = g_ptr_array_new ();
  g_autoptr (GPtrArray) names = g_ptr_array_new_with_free_func (g_free);
  g_autoptr (GHashTable) paths = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, g_free);

  g_ptr_array_add (dirs, (gpointer) g_get_user_data_dir ());
  for (const char *const *dir = g_get_system_data_dirs (); *dir != NULL; dir++)
    g_ptr_array_add (dirs, (gpointer) *dir);
  for (guint i = 0; i < dirs->len; i++)
    {
      g_autofree char *path = g_build_filename (dirs->pdata[i], folder, NULL);
      g_autoptr (GDir) dir = g_dir_open (path, 0, NULL);
      const char *name;

      while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
        if (g_str_has_suffix (name, ending) && !g_hash_table_contains (paths, name))
          {
            g_ptr_array_add (names, g_strdup (name));
            g_hash_table_insert (paths, names->pdata[names->len - 1], g_build_filename (path, name, NULL));
          }
    }
  g_ptr_array_sort (names, compare_names);
  for (guint i = 0; i < names->len; i++)
    programs_add (programs, g_hash_table_lookup (paths, names->pdata[i]), group);
  return programs;
}

/* The sandbox */

/* The command of PROGRAM in its sandbox, with FILE for %i. SIDE: it has a file to write to, as thumbnailers want it, and that is given
 * out when the program says that it is done; 0: it has none. */
static char **
dup_command (const char *bwrap, char **program, GFile *file, int side)
{
  static const char *const box[] = {
    "--ro-bind", "/usr", "/usr", "--symlink", "usr/bin", "/bin", "--symlink", "usr/sbin", "/sbin", "--symlink", "usr/lib", "/lib",
    "--symlink", "usr/lib64", "/lib64", "--ro-bind-try", "/etc/ld.so.cache", "/etc/ld.so.cache",
    "--ro-bind-try", "/etc/alternatives", "/etc/alternatives", "--ro-bind-try", "/etc/fonts", "/etc/fonts",
    "--ro-bind-try", "/var/cache/fontconfig", "/var/cache/fontconfig", "--proc", "/proc", "--dev", "/dev",
    "--size", MOST_TEMPORARY, "--tmpfs", "/dev/shm", "--remount-ro", "/dev", "--size", MOST_TEMPORARY, "--tmpfs", "/tmp",
    "--clearenv", "--setenv", "PATH", "/usr/bin:/bin", "--setenv", "HOME", "/tmp", "--setenv", "LANG", "C.UTF-8",
    "--setenv", "GIO_USE_VFS", "local", "--unshare-all", "--die-with-parent", "--chdir", "/",
  };
  g_autoptr (GStrvBuilder) words = g_strv_builder_new ();
  g_autofree char *path = g_file_get_path (file);
  g_autofree char *name = g_path_get_basename (path);
  const char *dot = strrchr (name, '.');
  /* The end of a name may tell a program what is in the file; the rest is none of its business. */
  gboolean plain = dot != NULL && dot[1] != '\0' && strspn (dot + 1, G_CSET_a_2_z G_CSET_A_2_Z G_CSET_DIGITS) == strlen (dot + 1);
  g_autofree char *inside = g_strconcat (INSIDE "/file", plain ? dot : "", NULL);
  g_autofree char *uri = g_strconcat ("file://", inside, NULL);
  g_autofree char *pixels = g_strdup_printf ("%d", side);

  g_strv_builder_add (words, bwrap);
  for (guint i = 0; i < G_N_ELEMENTS (box); i++)
    g_strv_builder_add (words, box[i]);
  /* One the user has put elsewhere. */
  if (!g_str_has_prefix (program[0], "/usr/") && !g_str_has_prefix (program[0], "/bin/"))
    g_strv_builder_add_many (words, "--ro-bind", program[0], program[0], NULL);
  /* Bound, and not handed over open: a descriptor can be opened anew by /proc, to write, whatever the sandbox shows of the disk. */
  g_strv_builder_add_many (words, "--ro-bind", path, inside, NULL);
  if (side > 0)
    g_strv_builder_add_many (words, "--size", MOST_MADE, "--tmpfs", INSIDE "/made", "--remount-ro", "/", "/bin/sh", "-c",
                             "out=$1; shift; \"$@\" >/dev/null && exec cat \"$out\"", "sh", INSIDE "/made/thumb.png", NULL);
  else
    g_strv_builder_add_many (words, "--remount-ro", "/", NULL);
  for (guint i = 0; program[i] != NULL; i++)
    {
      g_autoptr (GString) word = g_string_new (NULL);

      for (const char *at = program[i]; *at != '\0'; at++)
        if (*at != '%' || at[1] == '\0')
          g_string_append_c (word, *at);
        else
          switch (*++at)
            {
            case 'i':
              g_string_append (word, inside);
              break;
            case 'u':
              g_string_append (word, uri);
              break;
            case 'o':
              g_string_append (word, INSIDE "/made/thumb.png");
              break;
            case 's':
              g_string_append (word, pixels);
              break;
            case '%':
              g_string_append_c (word, '%');
              break;
            default:
              break;
            }
      g_strv_builder_add (words, word->str);
    }
  return g_strv_builder_end (words);
}

static void
set_limit (int what, rlim_t most)
{
  struct rlimit limit;

  if (getrlimit (what, &limit) != 0)
    return;
  limit.rlim_cur = limit.rlim_max = MIN (limit.rlim_max, most);
  setrlimit (what, &limit);
}

/* In the process that is to be the program, before it is that. In a session of its own it has no terminal,
 * and leads a group nobody leaves while the sandbox is made: bwrap's --new-session would leave it (banyan_box_stop()). */
static void
limit_itself (gpointer data)
{
  setsid ();
#ifndef __SANITIZE_ADDRESS__ /* what is built with us takes terabytes for itself then */
  set_limit (RLIMIT_DATA, MOST_MEMORY);
#endif
  set_limit (RLIMIT_FSIZE, MOST_FILE);
  set_limit (RLIMIT_CORE, 0);
}

/* systemd-run, where there is a systemd of the user that can hold a group of processes to its limits; NULL: there is none. */
static char *
dup_holder (void)
{
  g_autofree char *socket = g_build_filename (g_get_user_runtime_dir (), "systemd", "private", NULL);

  return access (socket, F_OK) == 0 ? g_find_program_in_path (HOLDER) : NULL;
}

/* PROGRAM sets out to look into FILE. SIDE: it makes a picture of so many pixels, which comes from its stdout; 0: it is given CHANNEL, a
 * descriptor that is closed here in any case, and says what it has to say there. NULL: it did not begin; without a sandbox the files of others
 * are looked into by nobody. One with a channel stays as long as somebody looks at the file, and has a limit for all it takes, if there is somebody to hold it to
 * that; for a thumbnailer, which has some seconds, that would take longer than its work. */
GSubprocess *
banyan_box_start (char **program, GFile *file, int side, int channel, GError **error)
{
  g_autofree char *bwrap = g_find_program_in_path ("bwrap");
  g_autoptr (GSubprocessLauncher) launcher = NULL;
  g_auto (GStrv) command = NULL;
  g_autofree char *holder = channel >= 0 ? dup_holder () : NULL;

  launcher = g_subprocess_launcher_new ((side > 0 ? G_SUBPROCESS_FLAGS_STDOUT_PIPE : G_SUBPROCESS_FLAGS_STDOUT_SILENCE) | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
  if (channel >= 0)
    g_subprocess_launcher_take_fd (launcher, channel, BANYAN_BOX_CHANNEL);
  if (bwrap == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "there is no bwrap");
      return NULL;
    }
  if (!g_file_is_native (file))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "the file is on no disk");
      return NULL;
    }
  command = dup_command (bwrap, program, file, side);
  if (holder != NULL)
    {
      /* It becomes the sandbox itself, so that its group is still the one that is killed. */
      /* The name of the file is as it is: ${...} in it would be another one, and maybe that of a file. */
      const char *const held[] = { holder, "--user", "--scope", "--quiet", "--collect", "--expand-environment=no", HELD_NAME, "-p", MOST_TOGETHER, "-p", "MemorySwapMax=0", "-p", MOST_TASKS, "--" };
      g_autoptr (GStrvBuilder) words = g_strv_builder_new ();

      for (guint i = 0; i < G_N_ELEMENTS (held); i++)
        g_strv_builder_add (words, held[i]);
      g_strv_builder_addv (words, (const char **) command);
      g_strfreev (command);
      command = g_strv_builder_end (words);
      /* The bus it is told of may be another one than that of its systemd. */
      g_subprocess_launcher_unsetenv (launcher, "DBUS_SESSION_BUS_ADDRESS");
    }
  g_subprocess_launcher_set_child_setup (launcher, limit_itself, NULL, NULL);
  return g_subprocess_launcher_spawnv (launcher, (const char *const *) command, error);
}

/* It is still the program that asks systemd for room, and has not begun with the file. */
static gboolean
is_holder (GSubprocess *process)
{
  const char *leader = g_subprocess_get_identifier (process);
  g_autofree char *path = leader != NULL ? g_strdup_printf ("/proc/%s/comm", leader) : NULL, *name = NULL;

  return path != NULL && g_file_get_contents (path, &name, NULL, NULL) && strcmp (name, HOLDER "\n") == 0;
}

static void
kill_all (GSubprocess *process)
{
  const char *leader = g_subprocess_get_identifier (process);

  if (leader != NULL)
    kill (-(pid_t) atoi (leader), SIGKILL);
  g_subprocess_force_exit (process);
}

typedef struct
{
  GSubprocess *process;
  guint looks;
} Stop;

static gboolean
stop_later (gpointer data)
{
  Stop *stop = data;

  if (++stop->looks < HOLDER_LOOKS && is_holder (stop->process))
    return G_SOURCE_CONTINUE;
  kill_all (stop->process);
  return G_SOURCE_REMOVE;
}

static void
stop_free (gpointer data)
{
  Stop *stop = data;

  g_object_unref (stop->process);
  g_free (stop);
}

/* It is killed, and with it goes all that it has begun and written. A sandbox takes along what is in it only once it stands, a few
 * ms after it was begun: so its whole group is killed. In the main thread. */
void
banyan_box_stop (GSubprocess *process)
{
  Stop *stop;

  if (!is_holder (process))
    {
      kill_all (process);
      return;
    }
  stop = g_new0 (Stop, 1);
  stop->process = g_object_ref (process);
  g_timeout_add_full (G_PRIORITY_DEFAULT, HOLDER_MSEC, stop_later, stop, stop_free);
}
