#pragma once
#include <glm/glm.hpp>
#include <vector>
#include <string>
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
  void Draw(Shader& shader, bool transparentPass = false) const;

private:
  //  render data
  unsigned int VAO, VBO, EBO;

  void setupMesh();
};
