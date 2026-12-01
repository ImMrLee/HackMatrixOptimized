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
  bool doubleSided = false;

  Mesh(vector<Vertex> vertices,
       vector<unsigned int> indices,
       vector<MeshTexture> textures,
       glm::vec3 emissiveColor = glm::vec3(0.0f),
       float alphaCutoff = 0.0f,
       bool doubleSided = false);
  void Draw(Shader& shader) const;

private:
  //  render data
  unsigned int VAO, VBO, EBO;

  void setupMesh();
};
