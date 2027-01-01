#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "WikiRenderStream.h"
#include "activities/Activity.h"

class GfxRenderer;
class MappedInputManager;

// What the article screen shows: the articles of an archive, or the mails. Both tasks use it, so hold the render lock
// around every call.
class Articles {
 public:
  virtual ~Articles() = default;
  // False when there is no such article.
  virtual bool title(uint32_t id, std::string& out) = 0;
  // Decodes the text into `sink`. False when it is damaged.
  virtual bool readArticle(uint32_t id, wiki::RenderSink& sink) = 0;
  // It is on screen now, from `position` on.
  virtual void opened(uint32_t id, const std::string& title, uint32_t position) = 0;
  // It was read up to `position`.
  virtual void left(uint32_t id, const std::string& title, uint32_t position) = 0;
  virtual bool isSaved(uint32_t id, const std::string& title) = 0;
  virtual void toggleSaved(uint32_t id, const std::string& title, uint32_t position) = 0;
  // A mail can be answered: the screen to do that in. Null when there is no memory for it.
  virtual bool canAnswer() const { return false; }
  virtual std::unique_ptr<Activity> answer(GfxRenderer&, MappedInputManager&, uint32_t) { return nullptr; }
};
