#include "gl_resource.h"

#include <mutex>
#include <vector>

namespace {

// Deliberately leaked: GL objects can be released during static destruction
// (for example the model cache at process exit), after a function-local static
// queue would already have been destroyed. The OS reclaims the storage.
struct RetiredResources
{
  std::mutex mutex;
  std::vector<GLuint> buffers;
  std::vector<GLuint> vertexArrays;
  std::vector<GLuint> textures;
};

RetiredResources&
queue()
{
  static auto* instance = new RetiredResources();
  return *instance;
}

} // namespace

namespace gl_retire {

void
buffer(GLuint id)
{
  if (id == 0) {
    return;
  }
  auto& q = queue();
  std::lock_guard<std::mutex> lock(q.mutex);
  q.buffers.push_back(id);
}

void
vertexArray(GLuint id)
{
  if (id == 0) {
    return;
  }
  auto& q = queue();
  std::lock_guard<std::mutex> lock(q.mutex);
  q.vertexArrays.push_back(id);
}

void
texture(GLuint id)
{
  if (id == 0) {
    return;
  }
  auto& q = queue();
  std::lock_guard<std::mutex> lock(q.mutex);
  q.textures.push_back(id);
}

void
drain()
{
  std::vector<GLuint> buffers;
  std::vector<GLuint> vertexArrays;
  std::vector<GLuint> textures;
  {
    auto& q = queue();
    std::lock_guard<std::mutex> lock(q.mutex);
    buffers.swap(q.buffers);
    vertexArrays.swap(q.vertexArrays);
    textures.swap(q.textures);
  }

  if (!textures.empty()) {
    glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
  }
  if (!buffers.empty()) {
    glDeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
  }
  if (!vertexArrays.empty()) {
    glDeleteVertexArrays(static_cast<GLsizei>(vertexArrays.size()),
                         vertexArrays.data());
  }
}

} // namespace gl_retire
