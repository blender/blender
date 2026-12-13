/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spseq
 */

#include <condition_variable>
#include <mutex>

#include "DNA_sequence_types.h"
#include "DNA_sound_types.h"

#include "BLI_task_c.hh"
#include "BLI_vector.hh"

#include "BKE_context.hh"
#include "BKE_global.hh"
#include "BKE_sound.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "ED_screen.hh"

#include "MEM_guardedalloc.h"

#include "sequencer_intern.hh"

namespace blender::ed::vse {

struct PreviewJobAudio {
  Main *bmain;
  bSound *sound;
};

struct PreviewJob {
  Vector<PreviewJobAudio> previews;
  std::mutex mutex;
  Scene *scene;
  int total = 0;
  int processed = 0;
  std::condition_variable preview_suspend_cond;
  bool running;
};

struct ReadSoundWaveformTask {
  PreviewJob *wm_job;
  PreviewJobAudio preview_job_audio;
  bool *stop;
};

static void free_preview_job(void *data)
{
  PreviewJob *pj = static_cast<PreviewJob *>(data);

  MEM_delete(pj);
}

static void free_read_sound_waveform_task(TaskPool *__restrict task_pool, void *data)
{
  UNUSED_VARS(task_pool);

  ReadSoundWaveformTask *task = static_cast<ReadSoundWaveformTask *>(data);

  {
    std::lock_guard lock(task->wm_job->mutex);
    task->wm_job->processed++;
  }
  task->wm_job->preview_suspend_cond.notify_one();

  MEM_delete(task);
}

static void execute_read_sound_waveform_task(TaskPool *__restrict /*task_pool*/, void *task_data)
{
  ReadSoundWaveformTask *task = static_cast<ReadSoundWaveformTask *>(task_data);
  const PreviewJobAudio &audio_job = task->preview_job_audio;
  BKE_sound_read_waveform(audio_job.bmain, audio_job.sound, task->stop);
}

/* Only this runs inside thread. */
static void preview_startjob(void *data, wmJobWorkerStatus *worker_status)
{
  TaskPool *task_pool = BLI_task_pool_create(nullptr, TASK_PRIORITY_LOW);
  PreviewJob *pj = static_cast<PreviewJob *>(data);

  while (true) {
    /* Wait until there's either a new audio job to process or one of the previously submitted jobs
     * is done. */
    std::unique_lock lock(pj->mutex);

    while (pj->previews.is_empty() && pj->processed != pj->total) {

      float current_progress = (pj->total > 0) ? float(pj->processed) / float(pj->total) : 1.0f;

      if (current_progress != worker_status->progress) {
        worker_status->progress = current_progress;
        worker_status->do_update = true;
      }

      pj->preview_suspend_cond.wait(lock);
    }

    if (pj->processed == pj->total) {
      pj->running = false;
      break;
    }

    if (G.is_break) {
      worker_status->stop = true;
    }

    if (worker_status->stop) {
      for (const PreviewJobAudio &previewjb : pj->previews) {
        BKE_sound_runtime_clear_waveform_loading_tag(previewjb.sound);
      }

      pj->previews.clear();
      pj->processed = 0;
      pj->total = 0;
      pj->running = false;

      break;
    }

    Vector<ReadSoundWaveformTask *> new_tasks;
    for (const PreviewJobAudio &previewjb : pj->previews) {
      ReadSoundWaveformTask *task = MEM_new_zeroed<ReadSoundWaveformTask>(
          "read sound waveform task");
      task->wm_job = pj;
      task->preview_job_audio = previewjb;
      task->stop = &worker_status->stop;
      new_tasks.append(task);
    }
    pj->previews.clear();

    lock.unlock();

    for (ReadSoundWaveformTask *task : new_tasks) {
      BLI_task_pool_push(
          task_pool, execute_read_sound_waveform_task, task, true, free_read_sound_waveform_task);
    }
  }

  BLI_task_pool_work_and_wait(task_pool);
  BLI_task_pool_free(task_pool);
}

static void preview_endjob(void *data)
{
  PreviewJob *pj = static_cast<PreviewJob *>(data);

  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, pj->scene);
}

void sequencer_preview_add_sound(const bContext *C, const Strip *strip)
{
  wmJob *wm_job;
  PreviewJob *pj;
  ScrArea *area = CTX_wm_area(C);

  wm_job = WM_jobs_get(CTX_wm_manager(C),
                       CTX_wm_window(C),
                       CTX_data_sequencer_scene(C),
                       "Generating strip previews...",
                       WM_JOB_PROGRESS,
                       WM_JOB_TYPE_SEQ_BUILD_PREVIEW);

  /* Get the preview job if it exists. */
  pj = static_cast<PreviewJob *>(WM_jobs_customdata_get(wm_job));

  /* There's no existing preview job. */
  if (!pj) {
    pj = MEM_new<PreviewJob>("preview rebuild job");

    pj->scene = CTX_data_sequencer_scene(C);
    pj->running = true;

    WM_jobs_customdata_set(wm_job, pj, free_preview_job);
    WM_jobs_timer(wm_job, 0.1, NC_SCENE | ND_SEQUENCER, NC_SCENE | ND_SEQUENCER);
    WM_jobs_callbacks(wm_job, preview_startjob, nullptr, nullptr, preview_endjob);
  }

  bool running = false;
  {
    std::lock_guard lock(pj->mutex);
    if (pj->running) {
      pj->previews.append({CTX_data_main(C), strip->sound});
      pj->total++;
      running = true;
    }
  }

  /* If the job exists but is not running, bail and try again on the next draw call. */
  if (!running) {
    /* Clear the sound loading tag to that it can be reattempted. */
    BKE_sound_runtime_clear_waveform_loading_tag(strip->sound);
    WM_event_add_notifier(C, NC_SCENE | ND_SPACE_SEQUENCER, CTX_data_sequencer_scene(C));
    return;
  }

  pj->preview_suspend_cond.notify_one();

  if (!WM_jobs_is_running(wm_job)) {
    G.is_break = false;
    WM_jobs_start(CTX_wm_manager(C), wm_job);
  }

  ED_area_tag_redraw(area);
}

}  // namespace blender::ed::vse
