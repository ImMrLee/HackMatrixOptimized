#pragma once
#include <glm/glm.hpp>
#include <vector>
#include <string>
#include "gl_resource.h"
#include "shader.h"

using namespace std;

struct Vertex
{
  glm::vec3 Position;
  glm::vec2 TexCoords;
  glm::vec3 Normal;
  glm::vec3 Tangent;
  glm::vec3 Bitangent;
};

struct MeshTexture
{
  unsigned int id;
  string type;
  string path;
};

class Mesh
{
public:
  // mesh data
  vector<Vertex> vertices;
  vector<unsigned int> indices;
  vector<MeshTexture> textures;
  glm::vec3 emissiveColor{ 0.0f };
  float alphaCutoff = 0.0f;
  float opacity = 1.0f;
  float metallic = 0.0f;
  float roughness = 0.5f;
  bool doubleSided = false;
  bool alphaBlend = false;
  // Local-space centre of the mesh bounding box; used to sort transparent
  // meshes back-to-front independently of their owning entity.
  glm::vec3 boundingCenter{ 0.0f };

  Mesh(vector<Vertex> vertices,
       vector<unsigned int> indices,
       vector<MeshTexture> textures,
       glm::vec3 emissiveColor = glm::vec3(0.0f),
       float alphaCutoff = 0.0f,
       bool doubleSided = false,
       bool alphaBlend = false,
       float opacity = 1.0f,
       float metallic = 0.0f,
       float roughness = 0.5f);
  // GPU names are owned by the RAII members below, so copies would double
  // delete. Meshes live in vectors, hence the explicit move operations.
  Mesh(const Mesh&) = delete;
  Mesh& operator=(const Mesh&) = delete;
  Mesh(Mesh&&) noexcept = default;
  Mesh& operator=(Mesh&&) noexcept = default;

  void Draw(Shader& shader, bool transparentPass = false) const;

private:
  //  render data
  GlVertexArray vao{ true };
  GlBuffer vbo{ GL_ARRAY_BUFFER };
  GlBuffer ebo{ GL_ELEMENT_ARRAY_BUFFER };

  void setupMesh();
};
