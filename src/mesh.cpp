#include "mesh.h"
#include <limits>
#include <vector>

using namespace std;

Mesh::Mesh(vector<Vertex> vertices,
           vector<unsigned int> indices,
           vector<MeshTexture> textures,
           glm::vec3 emissiveColor,
           float alphaCutoff,
           bool doubleSided,
           bool alphaBlend,
           float opacity,
           float metallic,
           float roughness)
  : emissiveColor(emissiveColor)
  , alphaCutoff(alphaCutoff)
  , opacity(opacity)
  , metallic(metallic)
  , roughness(roughness)
  , doubleSided(doubleSided)
  , alphaBlend(alphaBlend)
{
  this->vertices = std::move(vertices);
  this->indices = std::move(indices);
  this->textures = std::move(textures);

  if (!this->vertices.empty()) {
    glm::vec3 minBounds(std::numeric_limits<float>::max());
    glm::vec3 maxBounds(-std::numeric_limits<float>::max());
    for (const Vertex& vertex : this->vertices) {
      minBounds = glm::min(minBounds, vertex.Position);
      maxBounds = glm::max(maxBounds, vertex.Position);
    }
    boundingCenter = (minBounds + maxBounds) * 0.5f;
  }

  setupMesh();
}

void
Mesh::setupMesh()
{
  glBindVertexArray(vao);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);

  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)),
               vertices.empty() ? nullptr : vertices.data(),
               GL_STATIC_DRAW);

  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(indices.size() *
                                       sizeof(unsigned int)),
               indices.empty() ? nullptr : indices.data(),
               GL_STATIC_DRAW);

  // vertex positions
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)0);

  // vertex texture coords
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1,
                        2,
                        GL_FLOAT,
                        GL_FALSE,
                        sizeof(Vertex),
                        (void*)offsetof(Vertex, TexCoords));

  // vertex normals
  glEnableVertexAttribArray(2);
  glVertexAttribPointer(
    2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, Normal));

  // tangent-space basis for normal maps
  glEnableVertexAttribArray(3);
  glVertexAttribPointer(3,
                        3,
                        GL_FLOAT,
                        GL_FALSE,
                        sizeof(Vertex),
                        (void*)offsetof(Vertex, Tangent));
  glEnableVertexAttribArray(4);
  glVertexAttribPointer(4,
                        3,
                        GL_FLOAT,
                        GL_FALSE,
                        sizeof(Vertex),
                        (void*)offsetof(Vertex, Bitangent));

  glBindVertexArray(0);
}

void
Mesh::Draw(Shader& shader, bool transparentPass) const
{
  if (alphaBlend != transparentPass) {
    return;
  }
  shader.setVec3("emissiveColor", emissiveColor);
  shader.setFloat("alphaCutoff", alphaCutoff);
  shader.setFloat("materialOpacity", opacity);
  shader.setFloat("materialMetallic", metallic);
  shader.setFloat("materialRoughness", roughness);
  shader.setBool("hasEmissiveTexture", false);
  shader.setBool("hasNormalTexture", false);
  shader.setBool("hasMetalRoughnessTexture", false);

  unsigned int diffuseNr = 1;
  unsigned int specularNr = 1;
  unsigned int emissiveNr = 1;
  unsigned int normalNr = 1;
  unsigned int metalRoughnessNr = 1;
  for (unsigned int i = 0; i < textures.size(); i++) {
    glActiveTexture(GL_TEXTURE1 +
                    i); // activate proper texture unit before binding
    // retrieve texture number (the N in diffuse_textureN)
    string number;
    string name = textures[i].type;
    if (name == "texture_diffuse")
      number = std::to_string(diffuseNr++);
    else if (name == "texture_specular")
      number = std::to_string(specularNr++);
    else if (name == "texture_emissive") {
      number = std::to_string(emissiveNr++);
      shader.setBool("hasEmissiveTexture", true);
    } else if (name == "texture_normal") {
      number = std::to_string(normalNr++);
      shader.setBool("hasNormalTexture", true);
    } else if (name == "texture_metalRoughness") {
      number = std::to_string(metalRoughnessNr++);
      shader.setBool("hasMetalRoughnessTexture", true);
    }

    shader.setInt((name + number).c_str(), i + 1);
    glBindTexture(GL_TEXTURE_2D, textures[i].id);
  }
  glActiveTexture(GL_TEXTURE0);

  // draw mesh
  if (doubleSided) {
    glDisable(GL_CULL_FACE);
  }
  if (alphaBlend) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
  }
  glBindVertexArray(vao);
  glDrawElements(GL_TRIANGLES,
                 static_cast<GLsizei>(indices.size()),
                 GL_UNSIGNED_INT,
                 0);
  glBindVertexArray(0);
  if (alphaBlend) {
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
  }
  if (doubleSided) {
    glEnable(GL_CULL_FACE);
  }
}
